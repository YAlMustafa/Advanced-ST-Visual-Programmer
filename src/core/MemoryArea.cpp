#include "MemoryArea.h"

namespace ast {

void MemoryArea::reset(AreaKind k, const MemRange &r) {
    kind = k;
    range = r;
    data = QByteArray(int(r.size), kErased);
    defined = QByteArray(int(r.size), 0);
    baseline = data;
    device = QByteArray(int(r.size), kErased);
    hasDevice = false;
    filePath.clear();
    fileFormat.clear();
}

int MemoryArea::definedCount() const {
    int n = 0;
    for (char c : defined) n += c ? 1 : 0;
    return n;
}

int MemoryArea::modifiedCount() const {
    int n = 0;
    for (int i = 0; i < data.size(); ++i) n += data[i] != baseline[i] ? 1 : 0;
    return n;
}

int MemoryArea::mismatchCount() const {
    if (!hasDevice) return 0;
    int n = 0;
    for (int i = 0; i < data.size(); ++i) n += differsFromDevice(i) ? 1 : 0;
    return n;
}

void MemoryArea::setByte(int i, uint8_t v) {
    if (i < 0 || i >= data.size()) return;
    data[i] = char(v);
    defined[i] = 1;
}

void MemoryArea::clearAll() {
    data.fill(kErased);
    defined.fill(0);
    baseline = data;
    hasDevice = false;
    filePath.clear();
    fileFormat.clear();
}

int MemoryArea::applyImage(const Image &img, int *outside) {
    int placed = 0, out = 0;
    for (const auto &seg : img) {
        for (int k = 0; k < seg.bytes.size(); ++k) {
            uint32_t a = seg.addr + uint32_t(k);
            if (!range.contains(a)) { ++out; continue; }
            int i = int(a - range.start);
            data[i] = seg.bytes[k];
            defined[i] = 1;
            ++placed;
        }
    }
    if (outside) *outside = out;
    return placed;
}

void MemoryArea::setFromDevice(const QByteArray &bytes) {
    data = bytes.left(size());
    if (data.size() < size()) data.append(QByteArray(size() - data.size(), kErased));
    defined.fill(1);
    device = data;
    hasDevice = true;
    baseline = data;
}

Image MemoryArea::toImage(bool onlyDefined) const {
    Image img;
    if (!onlyDefined) {
        img.push_back({range.start, data});
        return img;
    }
    int i = 0;
    while (i < data.size()) {
        if (!defined[i]) { ++i; continue; }
        int j = i;
        while (j < data.size() && defined[j]) ++j;
        img.push_back({range.start + uint32_t(i), data.mid(i, j - i)});
        i = j;
    }
    return img;
}

QByteArray MemoryArea::definedBytes() const {
    QByteArray out;
    for (int i = 0; i < data.size(); ++i)
        if (defined[i]) out.append(data[i]);
    return out;
}

} // namespace ast
