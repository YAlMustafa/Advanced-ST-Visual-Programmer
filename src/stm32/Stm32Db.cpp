#include "Stm32Db.h"
#include "hw/SwimLink.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QXmlStreamReader>
#include <algorithm>
#include <vector>

namespace ast::stm32 {

namespace {

struct Node {
    QString tag;
    QHash<QString, QString> attrs;
    QString text;
    std::vector<Node> children;
    const Node *child(const QString &t) const {
        for (const auto &c : children) if (c.tag == t) return &c;
        return nullptr;
    }
    QString value(const QString &t) const {
        const Node *c = child(t);
        return c ? c->text.trimmed() : QString();
    }
    template <class F> void each(const QString &t, F f) const {
        for (const auto &c : children) if (c.tag == t) f(c);
    }
};

Node readNode(QXmlStreamReader &x) {
    Node n;
    n.tag = x.name().toString();
    for (const auto &a : x.attributes()) n.attrs.insert(a.name().toString(), a.value().toString());
    while (!x.atEnd()) {
        switch (x.readNext()) {
        case QXmlStreamReader::StartElement: n.children.push_back(readNode(x)); break;
        case QXmlStreamReader::EndElement: return n;
        case QXmlStreamReader::Characters: n.text += x.text(); break;
        default: break;
        }
    }
    return n;
}

QSet<int> parseConfigs(const QString &s) {
    QSet<int> out;
    for (const QString &p : s.split(',', Qt::SkipEmptyParts)) out.insert(int(parseNumber(p)));
    return out;
}

QString tidy(const QString &s) { return s.simplified(); }

ObBank parseBank(const Node &bank, const QSet<int> &configs) {
    ObBank b;
    b.iface = bank.attrs.value("interface");
    b.configs = configs;
    if (const Node *p = bank.child("Parameters")) {
        b.addr = parseNumber(p->attrs.value("address"));
        b.size = parseNumber(p->attrs.value("size"));
    }
    bank.each("Category", [&](const Node &cat) {
        cat.each("Field", [&](const Node &fn) {
            ObField f;
            f.category = tidy(cat.value("Name"));
            if (const Node *p = fn.child("Parameters")) {
                f.addr = parseNumber(p->attrs.value("address"));
                f.size = int(parseNumber(p->attrs.value("size")));
                f.name = tidy(p->attrs.value("name"));
            }
            const Node *bits = fn.child("AssignedBits");
            if (!bits) return;
            bits->each("Bit", [&](const Node &bn) {
                ObBit t;
                t.name = tidy(bn.value("Name"));
                t.description = tidy(bn.value("Description"));
                t.offset = int(parseNumber(bn.value("BitOffset")));
                t.width = int(parseNumber(bn.value("BitWidth")));
                t.access = bn.value("Access").trimmed().toUpper();
                if (t.access == "RRW" || t.access == "RWW" || t.access.isEmpty()) t.access = "RW";
                t.configs = parseConfigs(bn.attrs.value("config"));
                t.condition = bn.value("Condition").remove('>');
                if (const Node *e = bn.child("Equation")) {
                    t.hasEquation = true;
                    t.eqMul = parseNumber(e->attrs.value("multiplier"));
                    t.eqOff = parseNumber(e->attrs.value("offset"));
                }
                const Node *vals = bn.child("Values");
                if (vals) t.byBit = vals->attrs.value("ByBit") == "true";
                (vals ? *vals : bn).each("Val", [&](const Node &v) {
                    bool ok = false;
                    const uint32_t num = parseNumber(v.attrs.value("value"), &ok);
                    if (ok) t.values.push_back({num, tidy(v.text)});
                });
                if (!t.name.isEmpty() && t.width > 0 && t.offset + t.width <= 32) f.bits.push_back(t);
            });
            if (!f.bits.isEmpty()) b.fields.push_back(f);
        });
    });
    return b;
}

MemoryLayout parseLayout(const Node &cfg) {
    MemoryLayout l;
    l.configs = parseConfigs(cfg.attrs.value("config"));
    if (const Node *p = cfg.child("Parameters")) {
        l.addr = parseNumber(p->attrs.value("address"));
        l.size = parseNumber(p->attrs.value("size"));
    }
    const uint32_t al = parseNumber(cfg.value("Alignment"));
    if (al) l.align = int(al);
    int bankNo = 0;
    cfg.each("Bank", [&](const Node &bank) {
        ++bankNo;
        bank.each("Field", [&](const Node &f) {
            const Node *p = f.child("Parameters");
            if (!p) return;
            SectorRun r;
            r.addr = parseNumber(p->attrs.value("address"));
            r.size = parseNumber(p->attrs.value("size"));
            r.count = int(parseNumber(p->attrs.value("occurrence")));
            r.bank = bankNo;
            r.condition = f.value("Condition").remove('>');
            if (r.size && r.count) l.runs.push_back(r);
        });
    });
    return l;
}

QMutex g_mutex;

} // namespace

uint32_t parseNumber(const QString &in, bool *okOut) {
    QString s = in.trimmed();
    while (s.endsWith('U', Qt::CaseInsensitive) || s.endsWith('L', Qt::CaseInsensitive)) s.chop(1);
    bool ok = false;
    uint32_t v = 0;
    if (s.startsWith("0x", Qt::CaseInsensitive)) v = s.mid(2).toUInt(&ok, 16);
    else {
        v = s.toUInt(&ok, 10);
        if (!ok) v = s.toUInt(&ok, 16);
    }
    if (okOut) *okOut = ok;
    return ok ? v : 0;
}

DeviceDef Database::parse(const QByteArray &xml) {
    QXmlStreamReader x(xml);
    Node root;
    if (x.readNextStartElement()) root = readNode(x);
    const Node *dev = root.child("Device");
    if (!dev) throw LinkError(QStringLiteral("Device definition is not readable: %1").arg(x.errorString()));
    DeviceDef d;
    d.id = int(parseNumber(dev->value("DeviceID")));
    d.name = tidy(dev->value("Name"));
    d.series = tidy(dev->value("Series"));
    d.cpu = tidy(dev->value("CPU"));
    d.type = tidy(dev->value("Type"));
    dev->each("Boolean", [&](const Node &b) {
        if (const Node *r = b.child("ReadRegister"))
            d.conditions.insert(b.attrs.value("name"), {parseNumber(r->attrs.value("address")),
                                                        parseNumber(r->attrs.value("mask")), parseNumber(r->attrs.value("value"))});
    });
    if (const Node *cfgs = dev->child("Configurations")) {
        cfgs->each("Interface", [&](const Node &i) {
            QVector<ConfigRule> &rules = d.rules[i.attrs.value("name")];
            i.each("Configuration", [&](const Node &c) {
                ConfigRule r;
                r.number = int(parseNumber(c.attrs.value("number")));
                auto check = [&](const Node &n) {
                    r.checks.push_back({parseNumber(n.attrs.value("address")), parseNumber(n.attrs.value("mask")),
                                        parseNumber(n.attrs.value("value"))});
                };
                c.each("ReadRegister", check);
                for (const Node &group : c.children) {
                    if (group.tag == "MultiCore") {
                        group.each("ReadRegister", [&](const Node &n) { r.cores = int(parseNumber(n.attrs.value("value"))); });
                        continue;
                    }
                    group.each("WriteRegister", [&](const Node &n) {
                        r.writes.push_back({parseNumber(n.attrs.value("address")), parseNumber(n.attrs.value("value"))});
                    });
                    group.each("ReadRegister", check);
                }
                rules.push_back(r);
            });
        });
    }
    const Node *per = dev->child("Peripherals");
    if (!per) return d;
    per->each("Peripheral", [&](const Node &p) {
        const QString name = tidy(p.value("Name"));
        if (name == "Option Bytes") {
            p.each("Bank", [&](const Node &b) { d.optionBanks.push_back(parseBank(b, {})); });
            p.each("Configuration", [&](const Node &c) {
                const QSet<int> cfg = parseConfigs(c.attrs.value("config"));
                c.each("Bank", [&](const Node &b) { d.optionBanks.push_back(parseBank(b, cfg)); });
            });
            return;
        }
        if (tidy(p.value("Type")) != "Storage") return;
        MemoryDef m;
        m.name = name;
        bool ok = false;
        const uint32_t er = parseNumber(p.value("ErasedValue"), &ok);
        if (ok) m.erased = uint8_t(er);
        if (const Node *fs = p.child("FlashSize")) {
            m.sizeReg = parseNumber(fs->attrs.value("address"));
            m.defaultSize = parseNumber(fs->attrs.value("default"));
        }
        p.each("Configuration", [&](const Node &c) {
            const MemoryLayout l = parseLayout(c);
            if (l.size) m.layouts.push_back(l);
        });
        d.memories.push_back(m);
    });
    return d;
}

Database &Database::instance() {
    static Database db;
    return db;
}

Database::Database() {
    QStringList roots;
    const QString env = qEnvironmentVariable("AST_STM32_PACK");
    if (!env.isEmpty()) roots << env;
    if (QCoreApplication::instance()) roots << QCoreApplication::applicationDirPath() + "/stm32pack";
    for (const char *v : {"ProgramFiles", "ProgramW6432", "ProgramFiles(x86)"}) {
        const QString pf = qEnvironmentVariable(v);
        if (!pf.isEmpty()) roots << pf + "/STMicroelectronics/STM32Cube/STM32CubeProgrammer";
    }
    for (const QString &r : std::as_const(roots))
        if (open(r)) break;
}

bool Database::open(const QString &root) {
    const QDir r(root);
    const QString db = r.filePath("Data_Base");
    if (!QFileInfo::exists(db)) return false;
    QVector<DeviceInfo> index;
    for (const QFileInfo &fi : QDir(db).entryInfoList({"STM32_Prog_DB_0x*.xml"}, QDir::Files, QDir::Name)) {
        if (fi.completeBaseName().count('_') > 3) continue; // variants for the trace viewer
        QFile f(fi.filePath());
        if (!f.open(QIODevice::ReadOnly)) continue;
        // Only the header is needed for the list: stop as soon as it is complete.
        QXmlStreamReader x(f.read(4096));
        DeviceInfo d;
        d.file = fi.filePath();
        while (!x.atEnd()) {
            if (x.readNext() != QXmlStreamReader::StartElement) continue;
            const auto n = x.name();
            if (n == QLatin1String("DeviceID")) d.id = int(parseNumber(x.readElementText()));
            else if (n == QLatin1String("Type")) d.type = tidy(x.readElementText());
            else if (n == QLatin1String("CPU")) d.cpu = tidy(x.readElementText());
            else if (n == QLatin1String("Name")) d.name = tidy(x.readElementText());
            else if (n == QLatin1String("Series")) { d.series = tidy(x.readElementText()); break; }
        }
        if (d.id && !d.name.isEmpty()) index.push_back(d);
    }
    if (index.isEmpty()) return false;
    std::sort(index.begin(), index.end(), [](const DeviceInfo &a, const DeviceInfo &b) {
        return a.series == b.series ? a.name < b.name : a.series < b.series;
    });
    QMutexLocker lock(&g_mutex);
    m_root = root;
    m_dbDir = db;
    m_index = index;
    m_cache.clear();
    m_bundled = QFileInfo::exists(r.filePath("FlashLoader"));
    m_loaderDir = m_bundled ? r.filePath("FlashLoader") : r.filePath("bin/FlashLoader");
    m_externalDir = m_bundled ? r.filePath("ExternalLoader") : r.filePath("bin/ExternalLoader");
    return true;
}

const DeviceInfo *Database::find(int id) const {
    for (const auto &d : m_index) if (d.id == id) return &d;
    return nullptr;
}

std::shared_ptr<const DeviceDef> Database::load(int id) {
    QMutexLocker lock(&g_mutex);
    if (auto it = m_cache.constFind(id); it != m_cache.constEnd()) return *it;
    const DeviceInfo *info = find(id);
    if (!info) throw LinkError(QStringLiteral("Unknown STM32 device ID 0x%1").arg(id, 3, 16, QChar('0')));
    QFile f(info->file);
    if (!f.open(QIODevice::ReadOnly)) throw LinkError(QStringLiteral("Cannot read %1: %2").arg(info->file, f.errorString()));
    auto def = std::make_shared<const DeviceDef>(parse(f.readAll()));
    m_cache.insert(id, def);
    return def;
}

QString Database::loaderPath(int id) const {
    // The WB0/WL3 loaders drop the leading zero (0x1E.stldr), every other file has three digits.
    for (int width : {3, 2, 1}) {
        const QString p = QStringLiteral("%1/0x%2.stldr").arg(m_loaderDir, QStringLiteral("%1").arg(id, width, 16, QChar('0')).toUpper());
        if (QFileInfo::exists(p)) return p;
    }
    return {};
}

bool Database::hasFlashLoader(int id) const { return !loaderPath(id).isEmpty(); }

QByteArray Database::flashLoader(int id) const {
    QFile f(loaderPath(id));
    if (!f.open(QIODevice::ReadOnly))
        throw LinkError(QStringLiteral("There is no internal flash loader for device ID 0x%1").arg(id, 3, 16, QChar('0')));
    return f.readAll();
}

QStringList Database::externalLoaders() const {
    QStringList out;
    for (const QFileInfo &fi : QDir(m_externalDir).entryInfoList({"*.stldr"}, QDir::Files, QDir::Name)) out << fi.filePath();
    return out;
}

} // namespace ast::stm32
