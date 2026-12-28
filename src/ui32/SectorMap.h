#pragma once
#include "stm32/Target.h"
#include <QWidget>

namespace ast {

/// The flash as a grid of sectors, coloured by what happens to them.
class SectorMap : public QWidget {
    Q_OBJECT
public:
    explicit SectorMap(QWidget *parent = nullptr);
    void setRegion(const stm32::Region *r);        // nullptr = nothing connected
    void setPlanned(const Image &image);           // sectors the loaded files use
    void setState(uint32_t addr, uint32_t size, stm32::SectorState s);
    void resetStates();
    QSize sizeHint() const override { return {500, 120}; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override;

protected:
    void paintEvent(QPaintEvent *) override;
    bool event(QEvent *e) override;

private:
    struct Cell { uint32_t addr = 0, size = 0; bool planned = false; stm32::SectorState state = stm32::SectorState::Unknown; };
    void layout(int width, int *cols, int *cell) const;
    int cellAt(const QPoint &p) const;
    QColor color(const Cell &c) const;
    QVector<Cell> m_cells;                         // several sectors share a cell when there are very many
    Image m_image;
    static constexpr int kTop = 26;
};

} // namespace ast
