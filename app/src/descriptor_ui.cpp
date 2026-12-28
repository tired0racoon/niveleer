// SPDX-License-Identifier: MIT
#include "descriptor_ui.h"

#include "icon_kit.h"
#include "theme.h"

#include <QApplication>
#include <QByteArray>
#include <QCoreApplication>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QStyle>
#include <QStyleOption>
#include <QXmlStreamReader>

#include <cctype>
#include <cmath>
#include <map>
#include <memory>
#include <numbers>
#include <vector>

namespace modeler::app::descriptors {

QString text(const std::string& english) {
    if (english.empty()) return {};
    return QCoreApplication::translate("Commands", english.c_str());
}

namespace {

// ----- A small SVG reader for icons -----

// What a shape is made of (its class), in the colours of icon_kit.h.
enum class Paint { None, Ink, Top, Left, Right, Round, AccentTop, AccentLeft, AccentRight, AccentRound, Accent, Hole, Paper, Cut };

struct Style {
    Paint stroke = Paint::None, fill = Paint::None;  // any colour value counts as Ink, the icon's outline colour
    double width = 1.0;
    Qt::PenCapStyle cap = Qt::FlatCap;
    Qt::PenJoinStyle join = Qt::MiterJoin;
    std::vector<double> dash;
};

struct Shape {
    QPainterPath path;
    Style style;
};

struct Picture {
    QRectF viewBox{0, 0, 24, 24};
    std::vector<Shape> shapes;
};

// Numbers in SVG attribute lists: "-2-8", ".5.5", "1e-3", "3,4".
class Scanner {
public:
    explicit Scanner(const QString& s) : s_(s.toStdString()) {}
    void skip() {
        while (i_ < s_.size() && (std::isspace(static_cast<unsigned char>(s_[i_])) || s_[i_] == ',')) ++i_;
    }
    bool atEnd() {
        skip();
        return i_ >= s_.size();
    }
    bool peekNumber() {
        skip();
        if (i_ >= s_.size()) return false;
        const char c = s_[i_];
        return std::isdigit(static_cast<unsigned char>(c)) || c == '-' || c == '+' || c == '.';
    }
    char command() {
        skip();
        return i_ < s_.size() ? s_[i_++] : '\0';
    }
    bool number(double& out) {
        if (!peekNumber()) return false;
        const std::size_t start = i_;
        if (s_[i_] == '-' || s_[i_] == '+') ++i_;
        bool dot = false;
        while (i_ < s_.size()) {
            const char c = s_[i_];
            if (std::isdigit(static_cast<unsigned char>(c))) ++i_;
            else if (c == '.' && !dot) dot = true, ++i_;
            else break;
        }
        if (i_ < s_.size() && (s_[i_] == 'e' || s_[i_] == 'E')) {
            std::size_t j = i_ + 1;
            if (j < s_.size() && (s_[j] == '-' || s_[j] == '+')) ++j;
            if (j < s_.size() && std::isdigit(static_cast<unsigned char>(s_[j]))) {
                i_ = j;
                while (i_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[i_]))) ++i_;
            }
        }
        // Always a dot, whatever the C locale of the process says.
        bool ok = false;
        out = QByteArray::fromStdString(s_.substr(start, i_ - start)).toDouble(&ok);
        return ok;
    }
    // Arc flags may be written without separators ("a1 1 0 011 1").
    bool flag(bool& out) {
        skip();
        if (i_ >= s_.size() || (s_[i_] != '0' && s_[i_] != '1')) return false;
        out = s_[i_++] == '1';
        return true;
    }

private:
    std::string s_;
    std::size_t i_ = 0;
};

// SVG elliptical arc (endpoint form) as cubic segments.
void arcTo(QPainterPath& path, QPointF p0, double rx, double ry, double phiDeg, bool large, bool sweep, QPointF p1) {
    if (p0 == p1) return;
    rx = std::abs(rx), ry = std::abs(ry);
    if (rx < 1e-9 || ry < 1e-9) {
        path.lineTo(p1);
        return;
    }
    const double phi = phiDeg * std::numbers::pi / 180.0, c = std::cos(phi), s = std::sin(phi);
    const double dx = (p0.x() - p1.x()) / 2, dy = (p0.y() - p1.y()) / 2;
    const double x1 = c * dx + s * dy, y1 = -s * dx + c * dy;
    const double lambda = x1 * x1 / (rx * rx) + y1 * y1 / (ry * ry);
    if (lambda > 1) rx *= std::sqrt(lambda), ry *= std::sqrt(lambda);
    const double num = rx * rx * ry * ry - rx * rx * y1 * y1 - ry * ry * x1 * x1;
    const double den = rx * rx * y1 * y1 + ry * ry * x1 * x1;
    double k = den > 0 ? std::sqrt(std::max(0.0, num / den)) : 0;
    if (large == sweep) k = -k;
    const double cx1 = k * rx * y1 / ry, cy1 = -k * ry * x1 / rx;
    const double cx = c * cx1 - s * cy1 + (p0.x() + p1.x()) / 2, cy = s * cx1 + c * cy1 + (p0.y() + p1.y()) / 2;
    auto angle = [](double ux, double uy, double vx, double vy) {
        return std::atan2(ux * vy - uy * vx, ux * vx + uy * vy);
    };
    const double t1 = angle(1, 0, (x1 - cx1) / rx, (y1 - cy1) / ry);
    double dt = angle((x1 - cx1) / rx, (y1 - cy1) / ry, (-x1 - cx1) / rx, (-y1 - cy1) / ry);
    if (!sweep && dt > 0) dt -= 2 * std::numbers::pi;
    if (sweep && dt < 0) dt += 2 * std::numbers::pi;
    const int n = std::max(1, static_cast<int>(std::ceil(std::abs(dt) / (std::numbers::pi / 2) - 1e-9)));
    const double step = dt / n, kk = 4.0 / 3.0 * std::tan(step / 4);
    auto point = [&](double t, double ox, double oy) {
        // ox, oy: offset along the derivative (for control points).
        const double ex = rx * std::cos(t) + ox, ey = ry * std::sin(t) + oy;
        return QPointF(cx + c * ex - s * ey, cy + s * ex + c * ey);
    };
    for (int i = 0; i < n; ++i) {
        const double a = t1 + i * step, b = a + step;
        const QPointF c1 = point(a, -kk * rx * std::sin(a), kk * ry * std::cos(a));
        const QPointF c2 = point(b, kk * rx * std::sin(b), -kk * ry * std::cos(b));
        path.cubicTo(c1, c2, i == n - 1 ? p1 : point(b, 0, 0));
    }
}

QPainterPath parsePath(const QString& d) {
    QPainterPath path;
    Scanner sc(d);
    QPointF cur, start, lastCtrl;
    char cmd = 0, prev = 0;
    while (!sc.atEnd()) {
        if (!sc.peekNumber()) cmd = sc.command();
        else if (cmd == 'M') cmd = 'L';  // further pairs after a move are lines
        else if (cmd == 'm') cmd = 'l';
        const bool rel = std::islower(static_cast<unsigned char>(cmd));
        const QPointF base = rel ? cur : QPointF();
        double v[7];
        auto nums = [&](int n) {
            for (int i = 0; i < n; ++i)
                if (!sc.number(v[i])) return false;
            return true;
        };
        switch (std::toupper(static_cast<unsigned char>(cmd))) {
            case 'M':
                if (!nums(2)) return path;
                cur = base + QPointF(v[0], v[1]);
                start = cur;
                path.moveTo(cur);
                break;
            case 'L':
                if (!nums(2)) return path;
                cur = base + QPointF(v[0], v[1]);
                path.lineTo(cur);
                break;
            case 'H':
                if (!nums(1)) return path;
                cur.setX((rel ? cur.x() : 0) + v[0]);
                path.lineTo(cur);
                break;
            case 'V':
                if (!nums(1)) return path;
                cur.setY((rel ? cur.y() : 0) + v[0]);
                path.lineTo(cur);
                break;
            case 'C': {
                if (!nums(6)) return path;
                const QPointF c1 = base + QPointF(v[0], v[1]), c2 = base + QPointF(v[2], v[3]);
                cur = base + QPointF(v[4], v[5]);
                path.cubicTo(c1, c2, cur);
                lastCtrl = c2;
                break;
            }
            case 'S': {
                if (!nums(4)) return path;
                const char p = static_cast<char>(std::toupper(static_cast<unsigned char>(prev)));
                const QPointF c1 = (p == 'C' || p == 'S') ? cur * 2 - lastCtrl : cur;
                const QPointF c2 = base + QPointF(v[0], v[1]);
                cur = base + QPointF(v[2], v[3]);
                path.cubicTo(c1, c2, cur);
                lastCtrl = c2;
                break;
            }
            case 'Q': {
                if (!nums(4)) return path;
                const QPointF c = base + QPointF(v[0], v[1]);
                cur = base + QPointF(v[2], v[3]);
                path.quadTo(c, cur);
                lastCtrl = c;
                break;
            }
            case 'T': {
                if (!nums(2)) return path;
                const char p = static_cast<char>(std::toupper(static_cast<unsigned char>(prev)));
                const QPointF c = (p == 'Q' || p == 'T') ? cur * 2 - lastCtrl : cur;
                cur = base + QPointF(v[0], v[1]);
                path.quadTo(c, cur);
                lastCtrl = c;
                break;
            }
            case 'A': {
                bool large = false, sweep = false;
                if (!sc.number(v[0]) || !sc.number(v[1]) || !sc.number(v[2]) || !sc.flag(large) || !sc.flag(sweep) ||
                    !sc.number(v[3]) || !sc.number(v[4]))
                    return path;
                const QPointF to = base + QPointF(v[3], v[4]);
                arcTo(path, cur, v[0], v[1], v[2], large, sweep, to);
                cur = to;
                break;
            }
            case 'Z':
                path.closeSubpath();
                cur = start;
                break;
            default: return path;  // unknown command: keep what was read
        }
        prev = cmd;
    }
    return path;
}

std::vector<double> numbersOf(const QString& s) {
    std::vector<double> out;
    Scanner sc(s);
    double v = 0;
    while (sc.number(v)) out.push_back(v);
    return out;
}

void applyStyle(Style& st, const QXmlStreamAttributes& a) {
    auto has = [&](const char* n) { return a.hasAttribute(QLatin1String(n)); };
    auto val = [&](const char* n) { return a.value(QLatin1String(n)).toString().trimmed(); };
    if (has("stroke")) st.stroke = val("stroke") != "none" ? Paint::Ink : Paint::None;
    if (has("fill")) st.fill = val("fill") != "none" ? Paint::Ink : Paint::None;
    if (has("class")) {
        static const QHash<QString, Paint> fills = {
            {"top", Paint::Top}, {"left", Paint::Left}, {"right", Paint::Right}, {"round", Paint::Round},
            {"accent-top", Paint::AccentTop}, {"accent-left", Paint::AccentLeft}, {"accent-right", Paint::AccentRight},
            {"accent-round", Paint::AccentRound}, {"hole", Paint::Hole}, {"paper", Paint::Paper}};
        static const QHash<QString, Paint> lines = {
            {"line", Paint::Ink}, {"accent-line", Paint::Accent}, {"cut-line", Paint::Cut}};
        const QString c = val("class");
        if (auto it = fills.find(c); it != fills.end()) st.fill = *it, st.stroke = Paint::Ink;
        if (auto it = lines.find(c); it != lines.end()) st.stroke = *it, st.fill = Paint::None;
    }
    if (has("stroke-width")) st.width = val("stroke-width").toDouble();
    if (has("stroke-linecap")) {
        const QString c = val("stroke-linecap");
        st.cap = c == "round" ? Qt::RoundCap : c == "square" ? Qt::SquareCap : Qt::FlatCap;
    }
    if (has("stroke-linejoin")) {
        const QString j = val("stroke-linejoin");
        st.join = j == "round" ? Qt::RoundJoin : j == "bevel" ? Qt::BevelJoin : Qt::MiterJoin;
    }
    if (has("stroke-dasharray")) st.dash = val("stroke-dasharray") == "none" ? std::vector<double>{} : numbersOf(val("stroke-dasharray"));
}

std::shared_ptr<Picture> parse(const std::string& svg) {
    auto pic = std::make_shared<Picture>();
    QXmlStreamReader xml(QString::fromStdString(svg));
    std::vector<Style> stack{Style{}};
    stack.back().fill = Paint::Ink;  // SVG default: filled, not stroked
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isEndElement()) {
            if (stack.size() > 1) stack.pop_back();
            continue;
        }
        if (!xml.isStartElement()) continue;
        const auto a = xml.attributes();
        auto num = [&](const char* n, double def = 0) {
            return a.hasAttribute(QLatin1String(n)) ? a.value(QLatin1String(n)).toDouble() : def;
        };
        Style st = stack.back();
        applyStyle(st, a);
        stack.push_back(st);
        const auto name = xml.name();
        QPainterPath p;
        if (name == QLatin1String("svg")) {
            const auto vb = numbersOf(a.value(QLatin1String("viewBox")).toString());
            if (vb.size() == 4 && vb[2] > 0 && vb[3] > 0) pic->viewBox = QRectF(vb[0], vb[1], vb[2], vb[3]);
            continue;
        } else if (name == QLatin1String("path")) {
            p = parsePath(a.value(QLatin1String("d")).toString());
        } else if (name == QLatin1String("rect")) {
            const double w = num("width"), h = num("height");
            double rx = num("rx", -1), ry = num("ry", -1);
            if (rx < 0) rx = ry < 0 ? 0 : ry;
            if (ry < 0) ry = rx;
            if (w > 0 && h > 0) p.addRoundedRect(QRectF(num("x"), num("y"), w, h), rx, ry);
        } else if (name == QLatin1String("circle")) {
            const double r = num("r");
            if (r > 0) p.addEllipse(QPointF(num("cx"), num("cy")), r, r);
        } else if (name == QLatin1String("ellipse")) {
            p.addEllipse(QPointF(num("cx"), num("cy")), num("rx"), num("ry"));
        } else if (name == QLatin1String("line")) {
            p.moveTo(num("x1"), num("y1"));
            p.lineTo(num("x2"), num("y2"));
        } else if (name == QLatin1String("polyline") || name == QLatin1String("polygon")) {
            const auto v = numbersOf(a.value(QLatin1String("points")).toString());
            for (std::size_t i = 0; i + 1 < v.size(); i += 2) {
                if (i == 0) p.moveTo(v[0], v[1]);
                else p.lineTo(v[i], v[i + 1]);
            }
            if (name == QLatin1String("polygon")) p.closeSubpath();
        } else {
            continue;  // g and unknown elements: only their style counts
        }
        if (!p.isEmpty()) pic->shapes.push_back({p, st});
    }
    return pic;
}

// The brush of a shape; round ones are shaded across their width, like a cylinder.
QBrush brushOf(Paint paint, const icons::Palette& c, const QRectF& r) {
    auto round = [&](const QColor& lit, const QColor& shade) {
        QLinearGradient g(r.left(), 0, r.right(), 0);
        g.setColorAt(0, lit.lighter(108));
        g.setColorAt(1, shade);
        return QBrush(g);
    };
    switch (paint) {
        case Paint::None: return Qt::NoBrush;
        case Paint::Ink: return c.outline;
        case Paint::Top: return c.top;
        case Paint::Left: return c.left;
        case Paint::Right: return c.right;
        case Paint::Round: return round(c.left, c.right);
        case Paint::AccentTop: return c.accTop;
        case Paint::AccentLeft: return c.accLeft;
        case Paint::AccentRight: return c.accRight;
        case Paint::AccentRound: return round(c.accLeft, c.accRight);
        case Paint::Accent: return c.accent;
        case Paint::Hole: return c.hole;
        case Paint::Paper: return c.paper;
        case Paint::Cut: return c.cut;
    }
    return Qt::NoBrush;
}

class SvgEngine final : public QIconEngine {
public:
    explicit SvgEngine(std::shared_ptr<Picture> pic) : pic_(std::move(pic)) {}
    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override {
        const qreal dpr = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
        QPixmap pm = pixmap(rect.size() * dpr, mode, state);
        pm.setDevicePixelRatio(dpr);
        painter->drawPixmap(rect, pm);
    }
    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State) override {
        const bool dark = theme::isDark();
        const QString key = QString("%1x%2:%3:%4").arg(size.width()).arg(size.height()).arg(int(mode)).arg(dark);
        if (auto it = cache_.find(key); it != cache_.end()) return *it;
        const int s = std::max(1, std::min(size.width(), size.height()));
        QPixmap pm(s, s);
        pm.fill(Qt::transparent);
        {
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing);
            const QRectF vb = pic_->viewBox;
            const double k = s / std::max(vb.width(), vb.height());
            p.scale(k, k);
            p.translate(-vb.topLeft());
            const icons::Palette colours = icons::palette(dark);
            if (pic_->shapes.empty()) {
                p.setPen(QPen(colours.outline, 1.5));
                p.setBrush(Qt::NoBrush);
                p.drawRoundedRect(QRectF(vb.x() + vb.width() * 0.2, vb.y() + vb.height() * 0.2, vb.width() * 0.6,
                                         vb.height() * 0.6),
                                  vb.width() * 0.08, vb.width() * 0.08);
            }
            for (const Shape& sh : pic_->shapes) {
                if (sh.style.stroke != Paint::None) {
                    // Thin lines stay readable at small sizes.
                    const double w = std::max(sh.style.width, (sh.style.fill == Paint::None ? 1.1 : 0.6) / k);
                    QPen pen(brushOf(sh.style.stroke, colours, {}).color(), w, Qt::SolidLine, sh.style.cap, sh.style.join);
                    if (!sh.style.dash.empty()) {
                        QList<qreal> pattern;
                        for (double d : sh.style.dash) pattern << std::max(0.01, d / w);
                        if (pattern.size() % 2) pattern << pattern;  // SVG repeats odd lists
                        pen.setDashPattern(pattern);
                    }
                    p.setPen(pen);
                } else {
                    p.setPen(Qt::NoPen);
                }
                p.setBrush(brushOf(sh.style.fill, colours, sh.path.boundingRect()));
                p.drawPath(sh.path);
            }
        }
        if (mode == QIcon::Disabled) {
            QStyleOption opt;
            opt.palette = QApplication::palette();
            pm = QApplication::style()->generatedIconPixmap(mode, pm, &opt);
        }
        cache_.insert(key, pm);
        return pm;
    }
    QSize actualSize(const QSize& size, QIcon::Mode, QIcon::State) override {
        const int s = std::min(size.width(), size.height());
        return {s, s};
    }
    QIconEngine* clone() const override { return new SvgEngine(pic_); }

private:
    std::shared_ptr<Picture> pic_;
    QHash<QString, QPixmap> cache_;
};

struct KnownType {
    std::string name;
    std::string icon;
};

std::map<std::string, KnownType>& knownTypes() {
    static std::map<std::string, KnownType> types;
    return types;
}

}  // namespace

QIcon svgIcon(const std::string& svg) {
    static QHash<QString, QIcon> cache;
    const QString key = QString::fromStdString(svg);
    if (auto it = cache.find(key); it != cache.end()) return *it;
    QIcon icon(new SvgEngine(parse(svg)));
    cache.insert(key, icon);
    return icon;
}

void remember(const features::CommandDescriptor& d) {
    if (d.featureType.empty()) return;
    knownTypes()[d.featureType] = {d.name, d.icon};
}

QString typeLabel(const std::string& featureType) {
    auto it = knownTypes().find(featureType);
    return it == knownTypes().end() ? QString() : text(it->second.name);
}

QIcon typeIcon(const std::string& featureType) {
    auto it = knownTypes().find(featureType);
    return it == knownTypes().end() ? QIcon() : svgIcon(it->second.icon);
}

}  // namespace modeler::app::descriptors
