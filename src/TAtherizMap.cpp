#include "TAtherizMap.h"

#include <QEvent>
#include <QFontDatabase>
#include <QHash>
#include <QJsonArray>
#include <QMap>
#include <QPainter>
#include <QPainterPath>
#include <QRawFont>
#include <QRegularExpression>
#include <QTimer>
#include <QTransform>

#include <algorithm>
#include <optional>

namespace {

struct Glyph
{
    QString text;
    QColor foreground = Qt::white;
    bool hasForeground = false;
    QColor background = Qt::black;
    int width = 1;
    bool bold = false;
};

struct Overlay
{
    QString text;
    QColor color;
};

struct Cell
{
    Glyph glyph;
    std::optional<Overlay> overlay;
};

struct Legend
{
    Glyph glyph;
    QString description;
    std::optional<QPoint> position;
};

const QRegularExpression csi(QStringLiteral("\\x1b\\[([0-?]*)([ -/]*)([@-~])"));

int columns(char32_t c)
{
    const auto category = QChar::category(c);
    if (category == QChar::Mark_NonSpacing || category == QChar::Mark_SpacingCombining || category == QChar::Mark_Enclosing || category == QChar::Other_Control || category == QChar::Other_Format) {
        return 0;
    }
    return c >= 0x1100
                           && (c <= 0x115f || c == 0x2329 || c == 0x232a || (c >= 0x2e80 && c <= 0xa4cf && c != 0x303f) || (c >= 0xac00 && c <= 0xd7a3) || (c >= 0xf900 && c <= 0xfaff)
                               || (c >= 0xfe10 && c <= 0xfe19) || (c >= 0xfe30 && c <= 0xfe6f) || (c >= 0xff00 && c <= 0xff60) || (c >= 0xffe0 && c <= 0xffe6) || (c >= 0x20000 && c <= 0x3fffd))
                   ? 2
                   : 1;
}

enum class Palette { Terrain, Symbol };

QColor indexedColor(int i, Palette palette)
{
    static const QRgb basic[] = {0x2e3436, 0xcc0000, 0x4e9a06, 0xc4a000, 0x3465a4, 0x75507b, 0x06989a, 0xd3d7cf, 0x555753, 0xef2929, 0x8ae234, 0xfce94f, 0x729fcf, 0xad7fa8, 0x34e2e2, 0xeeeeec};
    // The web client decodes marker colors before drawing them over the terminal palette.
    static const QRgb symbol[] = {0x000000, 0x800000, 0x008000, 0x808000, 0x000080, 0x800080, 0x008080, 0xc0c0c0, 0x808080, 0xff0000, 0x00ff00, 0xffff00, 0x0000ff, 0xff00ff, 0x00ffff, 0xffffff};
    if (i < 16)
        return QColor::fromRgb(palette == Palette::Symbol ? symbol[i] : basic[i]);
    if (i >= 232) {
        const int shade = 8 + (i - 232) * 10;
        return QColor(shade, shade, shade);
    }
    i -= 16;
    const auto channel = [](int x) {
        return x ? 55 + 40 * x : 0;
    };
    return QColor(channel(i / 36), channel(i / 6 % 6), channel(i % 6));
}

void applySgr(Glyph& style, const QString& params, Palette palette)
{
    const auto fields = params.split(u';');
    for (qsizetype i = 0; i < fields.size(); ++i) {
        bool valid = false;
        const int value = fields[i].isEmpty() ? 0 : fields[i].toInt(&valid);
        if (!valid && !fields[i].isEmpty())
            continue;
        if (value == 0)
            style = {};
        if (value == 1)
            style.bold = true;
        if (value == 22)
            style.bold = false;
        if (value == 39) {
            style.foreground = Qt::white;
            style.hasForeground = false;
        }
        if (value == 49)
            style.background = Qt::black;
        if (value >= 30 && value <= 37) {
            style.foreground = indexedColor(value - 30, palette);
            style.hasForeground = true;
        }
        if (value >= 40 && value <= 47)
            style.background = indexedColor(value - 40, palette);
        if (value >= 90 && value <= 97) {
            style.foreground = indexedColor(value - 82, palette);
            style.hasForeground = true;
        }
        if (value >= 100 && value <= 107)
            style.background = indexedColor(value - 92, palette);
        if ((value == 38 || value == 48) && i + 1 < fields.size()) {
            QColor color;
            const int mode = fields[++i].toInt();
            if (mode == 2 && i + 3 < fields.size()) {
                color = QColor(fields[i + 1].toInt(), fields[i + 2].toInt(), fields[i + 3].toInt());
                i += 3;
            } else if (mode == 5 && i + 1 < fields.size()) {
                const int index = fields[++i].toInt();
                if (index >= 0 && index <= 255)
                    color = indexedColor(index, palette);
            }
            if (color.isValid()) {
                (value == 38 ? style.foreground : style.background) = color;
                if (value == 38)
                    style.hasForeground = true;
            }
        }
    }
}

std::optional<Overlay> parseOverlay(const QString& params)
{
    if (!params.startsWith(u'>'))
        return {};
    const auto fields = params.mid(1).split(u';');
    if (fields.size() != 4)
        return {};
    int values[4];
    for (int i = 0; i < 4; ++i) {
        bool ok = false;
        values[i] = fields[i].toInt(&ok);
        if (!ok || values[i] < 0 || (i > 0 && values[i] > 255))
            return {};
    }
    const auto c = static_cast<char32_t>(values[0]);
    if (c < 0x20 || c == 0xad || c > 0x10ffff || QChar::isSurrogate(c) || columns(c) != 1)
        return {};
    return Overlay{QString::fromUcs4(&c, 1), QColor(values[1], values[2], values[3])};
}

QList<Cell> parseRow(const QString& text, Glyph& style, Palette palette = Palette::Terrain)
{
    QList<Cell> cells;
    std::optional<Overlay> overlay;
    for (qsizetype i = 0; i < text.size();) {
        if (text[i] == u'\x1b') {
            const auto match = csi.match(text, i, QRegularExpression::NormalMatch, QRegularExpression::AnchorAtOffsetMatchOption);
            if (match.hasMatch()) {
                if (match.capturedView(3) == u"m")
                    applySgr(style, match.captured(1), palette);
                if (match.capturedView(2) == u"+" && match.capturedView(3) == u"z")
                    overlay = parseOverlay(match.captured(1));
                i = match.capturedEnd();
                continue;
            }
        }
        char32_t cp = text[i].unicode();
        if (text[i].isHighSurrogate() && i + 1 < text.size() && text[i + 1].isLowSurrogate()) {
            cp = QChar::surrogateToUcs4(text[i], text[i + 1]);
        }
        i += cp > 0xffff ? 2 : 1;
        const int width = columns(cp);
        if (!width) {
            if (!cells.isEmpty() && QChar::category(cp) == QChar::Mark_NonSpacing)
                cells.last().glyph.text += QString::fromUcs4(&cp, 1);
            continue;
        }
        style.text = QString::fromUcs4(&cp, 1);
        style.width = width;
        cells.append({style, width == 1 ? overlay : std::nullopt});
        overlay.reset();
    }
    return cells;
}

std::optional<QPoint> point(const QJsonValue& value)
{
    const auto xy = value.toArray();
    if (xy.size() < 2 || !xy[0].isDouble() || !xy[1].isDouble())
        return {};
    const int x = xy[0].toInt();
    const int y = xy[1].toInt();
    if (xy[0].toDouble() != x || xy[1].toDouble() != y || qAbs(qint64(x)) > 100000000 || qAbs(qint64(y)) > 100000000)
        return {};
    return QPoint(x, y);
}

QList<Legend> legendEntries(const QJsonArray& entries, int cols)
{
    QList<Legend> result;
    QHash<QString, int> nextHue;
    QHash<QPair<int, int>, qsizetype> group;
    QList<Legend> unplaced;
    QHash<qsizetype, QList<QString>> descriptions;
    QHash<qsizetype, QList<QColor>> groupColors;
    for (const auto& entry : entries) {
        const auto array = entry.toArray();
        const auto object = entry.toObject();
        const QString symbol = entry.isArray() ? array.at(0).toString() : object.value(QStringLiteral("symbol")).toString();
        Glyph style;
        const auto cells = parseRow(symbol.left(128), style, Palette::Symbol);
        if (cells.isEmpty())
            continue;
        auto glyph = cells.first().glyph;
        if (!glyph.hasForeground)
            glyph.foreground = QColor(190, 190, 190);
        if (cells.size() != 1 || glyph.width != 1 || glyph.text.toUcs4().size() != 1)
            glyph.text = QStringLiteral("?");
        QString desc = (entry.isArray() ? array.at(1) : object.value(QStringLiteral("desc"))).toString().left(256);
        desc.remove(csi);
        const auto pos = point(entry.isArray() ? array.at(2) : object.value(QStringLiteral("coords")));
        const QString key = glyph.text + (glyph.hasForeground ? glyph.foreground.name() : QString());
        auto hue = nextHue.find(key);
        if (hue == nextHue.end())
            nextHue.insert(key, 131);
        else {
            glyph.foreground = QColor::fromHslF(*hue / 360.0, 1.0, 0.5);
            glyph.hasForeground = true;
            glyph.background = Qt::black;
            *hue = (*hue + 137) % 360;
        }
        if (!pos) {
            unplaced.append({glyph, desc, pos});
            continue;
        }
        const QPair<int, int> coord(pos->x(), pos->y());
        const auto previous = group.constFind(coord);
        if (previous == group.cend()) {
            group.insert(coord, result.size());
            result.append({glyph, desc, pos});
            continue;
        }
        const auto index = *previous;
        auto& names = descriptions[index];
        auto& colors = groupColors[index];
        if (names.isEmpty()) {
            names.append(result[index].description);
            if (result[index].glyph.hasForeground)
                colors.append(result[index].glyph.foreground);
        }
        names.append(desc);
        if (glyph.hasForeground && colors.size() < 2)
            colors.append(glyph.foreground);
    }
    for (auto it = descriptions.cbegin(); it != descriptions.cend(); ++it) {
        QStringList combined;
        for (const auto& name : std::as_const(it.value())) {
            const auto count = it->count(name);
            const QString label = count > 1 ? QStringLiteral("%1 (%2)").arg(name).arg(count) : name;
            if (!combined.contains(label))
                combined.append(label);
        }
        QString desc = combined.join(QStringLiteral(", "));
        if (desc.size() > cols / 2)
            desc = desc.left(qMax(0, cols / 2 - 3)) + QStringLiteral("...");
        auto& entry = result[it.key()];
        entry.description = desc;
        const auto& colors = groupColors[it.key()];
        entry.glyph.background = colors.value(0, QColor(30, 60, 120));
        entry.glyph.foreground = colors.value(1, QColor(190, 190, 190));
    }
    result.append(unplaced);
    return result;
}

int rowWidth(const QList<Cell>& row)
{
    int width = 0;
    for (const auto& cell : row)
        width += cell.glyph.width;
    return width;
}

QList<QList<Cell>> buildLegend(const QJsonObject& frame, QList<Legend> entries, QSize size)
{
    const auto visible = frame.value(QStringLiteral("show_legend"));
    if ((!visible.isUndefined() && (visible.isNull() || (visible.isBool() && !visible.toBool()) || (visible.isDouble() && !visible.toDouble())))
        || (visible.isString() && QStringList{QString(), QStringLiteral("false"), QStringLiteral("0"), QStringLiteral("off"), QStringLiteral("no")}.contains(visible.toString().trimmed().toLower()))
        || entries.isEmpty() || size.height() < 5 || size.width() < 7)
        return {};
    const int budget = qMin(size.height() - 2, qMax(5, size.height() / 3)) - 2;
    const int maxWidth = size.width() - 4;
    auto item = [maxWidth](const Legend& entry) {
        Glyph style;
        auto cells = parseRow(QStringLiteral(" = ") + entry.description, style);
        const int target = maxWidth - 1;
        if (rowWidth(cells) > target) {
            while (!cells.isEmpty() && rowWidth(cells) > qMax(0, target - 3))
                cells.removeLast();
            cells.append(parseRow(maxWidth < 5 ? QStringLiteral(" …") : QStringLiteral("..."), style));
        }
        Glyph swatch;
        swatch.text = QStringLiteral(" ");
        swatch.background = entry.glyph.background;
        cells.prepend({swatch, Overlay{entry.glyph.text, entry.glyph.foreground}});
        return cells;
    };
    auto widthsFor = [&](int count) {
        QList<int> widths(count, 0);
        const int rows = (entries.size() + count - 1) / count;
        for (qsizetype i = 0; i < entries.size(); ++i)
            widths[i / rows] = qMax(widths[i / rows], rowWidth(item(entries[i])));
        return widths;
    };
    auto total = [](const QList<int>& widths) {
        int width = 1;
        for (int column : widths)
            width += column + 3;
        return width;
    };
    int count = (entries.size() + budget - 1) / budget;
    while (count > 1 && total(widthsFor(count)) > size.width())
        --count;
    if (entries.size() > count * budget)
        entries.resize(count * budget);
    auto widths = widthsFor(count);
    Glyph style;
    auto title = parseRow(frame.value(QStringLiteral("area")).toString(QStringLiteral("Legend")), style);
    while (!title.isEmpty() && rowWidth(title) > size.width() - 6)
        title.removeLast();
    widths.last() += qMax(0, rowWidth(title) + 6 - total(widths));
    auto header = parseRow(QStringLiteral("╭─ "), style);
    header.append(title);
    header.append(parseRow(QStringLiteral(" ") + QString(qMax(1, total(widths) - rowWidth(header) - 2), u'─') + u'╮', style));
    QList<QList<Cell>> lines{header};
    const int rows = (entries.size() + count - 1) / count;
    for (int y = 0; y < rows; ++y) {
        auto row = parseRow(QStringLiteral("│"), style);
        for (int c = 0; c < count; ++c) {
            auto contents = c * rows + y < entries.size() ? item(entries[c * rows + y]) : QList<Cell>();
            row.append(parseRow(QStringLiteral(" "), style));
            row.append(contents);
            row.append(parseRow(QString(qMax(0, widths[c] - rowWidth(contents)) + 1, u' ') + u'│', style));
        }
        lines.append(row);
    }
    QString footer = QStringLiteral("╰");
    for (int c = 0; c < count; ++c)
        footer += QString(widths[c] + 2, u'─') + (c + 1 == count ? u'╯' : u'┴');
    lines.append(parseRow(footer, style));
    return lines;
}

QJsonArray mergeHighlights(const QJsonValue& before, const QJsonValue& after)
{
    QMap<QPair<int, int>, QJsonArray> colors;
    for (const auto& input : {before, after}) {
        for (const auto& value : input.isArray() ? input.toArray() : QJsonArray{input}) {
            const auto object = value.toObject();
            const auto rgb = object.value(QStringLiteral("color")).toArray();
            if (rgb.size() != 3 || std::any_of(rgb.begin(), rgb.end(), [](auto channel) {
                    return channel.toInt(-1) < 0 || channel.toInt() > 255;
                }))
                continue;
            for (const auto& coord : object.value(QStringLiteral("coords")).toArray()) {
                if (const auto p = point(coord))
                    colors[{p->x(), p->y()}] = rgb;
            }
        }
    }
    QJsonArray result;
    for (auto it = colors.cbegin(); it != colors.cend(); ++it) {
        result.append(QJsonObject{{QStringLiteral("color"), it.value()}, {QStringLiteral("coords"), QJsonArray{QJsonArray{it.key().first, it.key().second}}}});
    }
    return result;
}

} // namespace

TAtherizMap::TAtherizMap(QWidget* parent)
: QWidget(parent)
{
    setObjectName(QStringLiteral("atherizMapTerminal"));
    //: Accessible name for the Atheriz map display.
    setAccessibleName(tr("Atheriz map terminal"));
    static const int fontId = QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/KreativeSquare.ttf"));
    QFont f = font();
    const auto families = QFontDatabase::applicationFontFamilies(fontId);
    if (!families.isEmpty())
        f.setFamily(families.first());
    f.setPixelSize(19);
    setFont(f);
    setFocusPolicy(Qt::NoFocus);
}

void TAtherizMap::receive(const QString& message, const QJsonObject& payload)
{
    const auto background = QStringLiteral("background");
    if (message == QStringLiteral("Enable") || message == QStringLiteral("Disable")) {
        mWanted = message == QStringLiteral("Enable");
        updateVisibility();
    } else if (message == QStringLiteral("GetSize")) {
        reportSize(true);
    } else if (message == QStringLiteral("Frame") && payload.value(QStringLiteral("map")).isString()) {
        auto highlights = mergeHighlights(mFrame.value(background), payload.value(background));
        highlights = mergeHighlights(highlights, mPending.value(background));
        mFrame = payload;
        mFrame.insert(background, highlights);
        mPending = {};
    } else if (message == QStringLiteral("Background")) {
        auto& target = mFrame.isEmpty() ? mPending : mFrame;
        target.insert(background, mergeHighlights(target.value(background), payload.value(background)));
    } else if (message == QStringLiteral("Unbackground")) {
        mFrame.remove(background);
        mPending = {};
    } else if (!mFrame.isEmpty() && message == QStringLiteral("Position")) {
        mFrame.insert(QStringLiteral("pos"), payload.value(QStringLiteral("pos")));
        if (payload.value(QStringLiteral("symbol")).isString())
            mFrame.insert(QStringLiteral("symbol"), payload.value(QStringLiteral("symbol")));
    } else if (!mFrame.isEmpty() && message == QStringLiteral("Legend")) {
        for (const auto& key : {QStringLiteral("legend"), QStringLiteral("area"), QStringLiteral("show_legend")}) {
            if (payload.contains(key))
                mFrame.insert(key, payload.value(key));
        }
    }
    update();
}

void TAtherizMap::setReaderMode(bool enabled)
{
    mReader = enabled;
    updateVisibility();
}

void TAtherizMap::reset()
{
    mFrame = {};
    mPending = {};
    mWanted = false;
    updateVisibility();
}

void TAtherizMap::updateVisibility()
{
    const bool visible = mWanted && !mReader;
    if (visible == !isHidden())
        return;
    setVisible(visible);
    mReportedSize = {};
    if (visibilityChanged)
        visibilityChanged(visible);
    if (visible)
        QTimer::singleShot(0, this, [this] {
            reportSize();
        });
}

QSize TAtherizMap::cellSize() const
{
    const QFontMetrics metrics(font());
    return {qMax(1, metrics.horizontalAdvance(u'M')), qMax(1, metrics.height())};
}

QSize TAtherizMap::gridSize() const
{
    const auto cell = cellSize();
    return {width() / cell.width(), height() / cell.height()};
}

void TAtherizMap::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    QTimer::singleShot(0, this, [this] {
        reportSize();
    });
}

void TAtherizMap::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::FontChange) {
        mOutlines.clear();
        mBoldOutlines.clear();
        QTimer::singleShot(0, this, [this] {
            reportSize();
        });
    }
}

void TAtherizMap::reportSize(bool force)
{
    if (!isVisible() || !sizeChanged)
        return;
    auto grid = gridSize();
    if (grid.isEmpty())
        return;
    grid.setHeight(qMax(1, grid.height() - 1));
    if (!force && grid == mReportedSize)
        return;
    mReportedSize = grid;
    sizeChanged(grid);
}

void TAtherizMap::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.fillRect(rect(), Qt::black);
    const auto grid = gridSize();
    if (grid.isEmpty() || mFrame.isEmpty())
        return;

    const auto anchor = point(QJsonArray{mFrame.value(QStringLiteral("min_x")).toInt(), mFrame.value(QStringLiteral("max_y")).toInt()}).value_or(QPoint());
    auto relative = [anchor](QPoint p) {
        return QPoint(p.x() - anchor.x(), anchor.y() - p.y());
    };
    auto entries = legendEntries(mFrame.value(QStringLiteral("legend")).toArray(), grid.width());
    const auto playerPos = point(mFrame.value(QStringLiteral("pos")));
    Glyph style;
    const QString symbol = mFrame.value(QStringLiteral("symbol")).toString();
    const auto playerCells = parseRow(symbol, style, Palette::Symbol);
    std::optional<Glyph> player;
    if (!playerCells.isEmpty()) {
        player = playerCells.first().glyph;
        if (playerCells.size() != 1 || player->width != 1 || player->text.toUcs4().size() != 1)
            player->text = QStringLiteral("?");
        if (!player->hasForeground)
            player->foreground = Qt::white;
    }
    auto legendItems = entries;
    if (player)
        legendItems.prepend({*player, QStringLiteral("you"), {}});
    const auto legend = buildLegend(mFrame, legendItems, grid);
    const int reserved = legend.isEmpty() ? 0 : legend.size() + 1;
    const int availableRows = qMax(1, grid.height() - reserved);

    QList<QList<Cell>> terrain;
    style = {};
    for (const auto& line : mFrame.value(QStringLiteral("map")).toString().split(u'\n'))
        terrain.append(parseRow(line, style));
    for (const auto& value : mFrame.value(QStringLiteral("background")).toArray()) {
        const auto item = value.toObject();
        const auto rgb = item.value(QStringLiteral("color")).toArray();
        for (const auto& coord : item.value(QStringLiteral("coords")).toArray()) {
            const QPoint p = relative(*point(coord));
            if (p.x() < 0 || p.y() < 0 || p.y() >= terrain.size())
                continue;
            auto& row = terrain[p.y()];
            if (p.x() - row.size() > 10000)
                continue;
            if (p.x() >= row.size())
                row.resize(p.x() + 1);
            row[p.x()].glyph.background = QColor(rgb[0].toInt(), rgb[1].toInt(), rgb[2].toInt());
        }
    }
    auto place = [&terrain](QPoint p, const Glyph& glyph) {
        if (p.y() < 0 || p.y() >= terrain.size() || p.x() < 0 || p.x() >= terrain[p.y()].size())
            return;
        auto& cell = terrain[p.y()][p.x()];
        if (cell.glyph.width == 1)
            cell.overlay = Overlay{glyph.text, glyph.foreground};
    };
    for (const auto& entry : entries) {
        if (entry.position)
            place(relative(*entry.position), entry.glyph);
    }
    if (player && playerPos)
        place(*playerPos, *player);

    int mapWidth = 0;
    for (const auto& row : terrain)
        mapWidth = qMax(mapWidth, rowWidth(row));
    int xStart = 0;
    int yStart = 0;
    if (playerPos) {
        if (playerPos->y() >= 0 && playerPos->y() < terrain.size()) {
            const auto& row = terrain[playerPos->y()];
            int column = 0;
            for (int i = 0; i < qMin(playerPos->x(), row.size()); ++i)
                column += row[i].glyph.width;
            xStart = qBound(0, column - grid.width() / 2, qMax(0, mapWidth - grid.width()));
        }
        yStart = qBound(0, playerPos->y() - availableRows / 2, qMax(0, int(terrain.size()) - availableRows));
    }
    const int rows = qMin(availableRows, int(terrain.size()) - yStart);
    QList<QList<Cell>> cropped;
    int visibleWidth = 0;
    for (int y = 0; y < rows; ++y) {
        QList<Cell> line;
        int x = 0;
        for (const auto& cell : std::as_const(terrain[y + yStart])) {
            if (x >= xStart + grid.width())
                break;
            if (x >= xStart && x + cell.glyph.width <= xStart + grid.width())
                line.append(cell);
            else if (x < xStart && x + cell.glyph.width > xStart)
                line.append(Cell{});
            x += cell.glyph.width;
        }
        visibleWidth = qMax(visibleWidth, rowWidth(line));
        cropped.append(line);
    }

    const auto size = cellSize();
    const auto displayFont = font();
    const int baseline = QFontMetrics(displayFont).ascent();
    QFont normal = displayFont;
    normal.setBold(false);
    QFont bold = normal;
    bold.setBold(true);

    // Use design units so rounding at the display size cannot shift a stroke off the cell edge.
    const int designSize = qRound(QRawFont::fromFont(normal).unitsPerEm());
    QFont outlineFont = normal;
    outlineFont.setPixelSize(qMax(1, designSize));
    outlineFont.setHintingPreference(QFont::PreferNoHinting);
    const QRawFont regularFace = QRawFont::fromFont(outlineFont);
    const QFontMetricsF designMetrics(outlineFont);
    const qreal columnWidth = designMetrics.horizontalAdvance(u'M');
    const qreal rowHeight = designMetrics.height();
    const auto toDevice = painter.deviceTransform();
    const auto fromDevice = toDevice.inverted();
    // Snap both cells to the same device pixel at their shared boundary.
    const auto snap = [&](const QPointF& point) {
        return fromDevice.map(QPointF(toDevice.map(point).toPoint()));
    };
    painter.setRenderHint(QPainter::Antialiasing);

    const auto paintGlyph = [&](const QString& text, const QColor& color, const QRectF& cell, int columns, bool isBold) {
        auto& cache = isBold ? mBoldOutlines : mOutlines;
        auto* path = cache.object(text);
        if (!path) {
            std::optional<QPainterPath> outline;
            QFont glyphFont = outlineFont;
            QRawFont face = regularFace;
            bool syntheticBold = false;
            if (isBold) {
                glyphFont.setBold(true);
                face = QRawFont::fromFont(glyphFont);
                syntheticBold = face.styleName() == regularFace.styleName();
                if (syntheticBold) {
                    face = regularFace;
                    glyphFont = outlineFont;
                }
            }
            const auto glyphs = face.glyphIndexesForString(text);
            if (designSize > 0 && columnWidth > 0 && rowHeight > 0 && !glyphs.isEmpty() && !glyphs.contains(0)) {
                if (glyphs.size() == 1) {
                    // Qt text shaping can substitute emoji even when the map font supplies the glyph.
                    outline = face.pathForGlyph(glyphs.first()).translated(0, designMetrics.ascent());
                } else {
                    outline.emplace();
                    outline->setFillRule(Qt::WindingFill);
                    outline->addText(QPointF(0, designMetrics.ascent()), glyphFont, text);
                }
                if (outline->isEmpty() && !text.trimmed().isEmpty())
                    outline.reset();
                else if (syntheticBold) {
                    QPainterPathStroker embolden;
                    embolden.setWidth(designSize / 24.0);
                    embolden.setJoinStyle(Qt::MiterJoin);
                    *outline = outline->united(embolden.createStroke(*outline));
                }
            }
            path = new std::optional<QPainterPath>(std::move(outline));
            cache.insert(text, path);
        }
        if (*path) {
            const QTransform transform(cell.width() / (columns * columnWidth), 0, 0, cell.height() / rowHeight, cell.x(), cell.y());
            painter.fillPath(transform.map(**path), color);
        } else {
            painter.setFont(isBold ? bold : normal);
            painter.setPen(color);
            painter.drawText(cell.topLeft() + QPointF(0, baseline), text);
        }
    };

    auto paintRow = [&](const QList<Cell>& row, int x, int y, bool legendRow = false) {
        for (const auto& cell : row) {
            const auto topLeft = snap(QPointF(x * size.width(), y * size.height()));
            const auto bottomRight = snap(QPointF((x + cell.glyph.width) * size.width(), (y + 1) * size.height()));
            const QRectF rect(topLeft, bottomRight);
            painter.fillRect(rect, cell.glyph.background);
            painter.save();
            painter.setClipRect(rect);
            paintGlyph(cell.glyph.text, legendRow ? QColor(190, 190, 190) : cell.glyph.foreground, rect, cell.glyph.width, cell.glyph.bold);
            if (cell.overlay) {
                paintGlyph(cell.overlay->text, cell.overlay->color, rect, cell.glyph.width, displayFont.bold());
            }
            painter.restore();
            x += cell.glyph.width;
        }
    };
    const int top = qMax(0, (grid.height() - rows - reserved) / 2);
    const int left = qMax(0, (grid.width() - visibleWidth) / 2);
    for (int y = 0; y < cropped.size(); ++y)
        paintRow(cropped[y], left, top + y);
    if (!legend.isEmpty()) {
        const int legendLeft = qMax(0, (grid.width() - rowWidth(legend.first())) / 2);
        const int legendTop = qMin(top + rows + 1, grid.height() - int(legend.size()));
        for (int y = 0; y < legend.size(); ++y)
            paintRow(legend[y], legendLeft, legendTop + y, true);
    }
}
