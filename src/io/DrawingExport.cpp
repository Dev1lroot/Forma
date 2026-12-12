// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DrawingExport.h"

#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QPageSize>
#include <QPainter>
#include <QPainterPath>
#include <QPdfWriter>
#include <QRegularExpression>

#include <cmath>

namespace forma {

namespace {

// ISO 3098 sizes the capitals: a font's capitals are about 0.72 of its size.
constexpr double kCapRatio = 0.72;
const char* kFontFamily = "DejaVu Sans";

QString num(double v) { return QString::number(v, 'f', 3).remove(QRegularExpression(QStringLiteral("\\.?0+$"))); }

QString hexColor(const Color& c) {
    auto b = [](float v) { return std::clamp((int)std::lround(v * 255), 0, 255); };
    return QStringLiteral("#%1%2%3").arg(b(c.r), 2, 16, QLatin1Char('0')).arg(b(c.g), 2, 16, QLatin1Char('0')).arg(b(c.b), 2, 16, QLatin1Char('0'));
}

QString esc(const std::string& s) { return QString::fromStdString(s).toHtmlEscaped(); }

const char* dashSvg(LineKind k) {
    switch (k) {
    case LineKind::Hidden: return "3 0.75";
    case LineKind::Center: return "6 0.75 0.25 0.75";
    default: return nullptr;
    }
}

} // namespace

QByteArray drawingToSvg(const Drawing& d) {
    const double H = d.height;
    auto X = [](double x) { return num(x); };
    auto Y = [&](double y) { return num(H - y); };
    QString s;
    s += QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
    s += QStringLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%1mm\" height=\"%2mm\" viewBox=\"0 0 %1 %2\">\n")
             .arg(num(d.width), num(d.height));
    if (!d.title.empty()) s += QStringLiteral("<title>%1</title>\n").arg(esc(d.title));
    s += QStringLiteral("<style>path,line,polyline,polygon{fill:none;stroke:#000;stroke-linecap:round;stroke-linejoin:round}"
                        ".VISIBLE{stroke-width:0.5}.HIDDEN{stroke-width:0.25;stroke-dasharray:3 0.75;stroke-linecap:butt}"
                        ".DIMENSIONS{stroke-width:0.25}.CENTER{stroke-width:0.25;stroke-dasharray:6 0.75 0.25 0.75;stroke-linecap:butt}"
                        ".FRAME{stroke-width:0.7}.TITLEBLOCK{stroke-width:0.35}"
                        "text{font-family:'%1',Arial,sans-serif;fill:#000;stroke:none}</style>\n")
             .arg(QString::fromLatin1(kFontFamily));
    s += QStringLiteral("<rect width=\"%1\" height=\"%2\" fill=\"#fff\"/>\n").arg(num(d.width), num(d.height));
    for (const DrawingFill& f : d.fills) {
        QString path;
        for (const auto& L : f.loops) {
            for (size_t i = 0; i < L.size(); ++i) path += (i ? QStringLiteral(" L") : QStringLiteral("M")) + X(L[i].x) + ' ' + Y(L[i].y);
            path += QStringLiteral(" Z ");
        }
        s += QStringLiteral("<path d=\"%1\" style=\"fill:%2;stroke:none\" fill-rule=\"evenodd\"/>\n").arg(path.trimmed(), hexColor(f.color));
    }
    for (const DrawingLine& l : d.lines) {
        if (l.pts.size() < 2) continue;
        const QString cls = QString::fromLatin1(lineLayer(l.kind));
        if (l.pts.size() == 2 && !l.closed) {
            s += QStringLiteral("<line class=\"%1\" x1=\"%2\" y1=\"%3\" x2=\"%4\" y2=\"%5\"/>\n")
                     .arg(cls, X(l.pts[0].x), Y(l.pts[0].y), X(l.pts[1].x), Y(l.pts[1].y));
            continue;
        }
        QString pts;
        for (const Vec2& p : l.pts) pts += X(p.x) + ',' + Y(p.y) + ' ';
        s += QStringLiteral("<%1 class=\"%2\" points=\"%3\"/>\n").arg(l.closed ? QStringLiteral("polygon") : QStringLiteral("polyline"), cls, pts.trimmed());
    }
    for (const DrawingText& t : d.texts) {
        const double fs = t.height / kCapRatio;
        const double dy = t.valign == 1 ? t.height / 2 : t.valign == 2 ? t.height : 0; // down from the point, before turning
        const char* anchor = t.halign == 1 ? "middle" : t.halign == 2 ? "end" : "start";
        const QString x = X(t.at.x), y = Y(t.at.y);
        s += QStringLiteral("<text x=\"%1\" y=\"%2\" font-size=\"%3\" text-anchor=\"%4\"%5%6>%7</text>\n")
                 .arg(x, num(H - t.at.y + dy), num(fs), QString::fromLatin1(anchor),
                      t.angle != 0 ? QStringLiteral(" transform=\"rotate(%1 %2 %3)\"").arg(num(-t.angle), x, y) : QString(),
                      t.bold ? QStringLiteral(" font-weight=\"bold\"") : QString(), esc(t.text));
    }
    s += QStringLiteral("</svg>\n");
    return s.toUtf8();
}

QByteArray drawingToDxf(const Drawing& d) {
    QString o;
    auto g = [&](int code, const QString& v) { o += QString::number(code) + '\n' + v + '\n'; };
    auto gn = [&](int code, double v) { g(code, num(v)); };
    // Text as R12 keeps it: ASCII, anything else as \U+XXXX.
    auto dxfText = [](const std::string& s) {
        QString out;
        for (const QChar c : QString::fromStdString(s)) {
            if (c.unicode() < 128) out += c;
            else out += QStringLiteral("\\U+%1").arg((int)c.unicode(), 4, 16, QLatin1Char('0')).toUpper();
        }
        return out;
    };
    g(0, "SECTION"); g(2, "HEADER");
    g(9, "$ACADVER"); g(1, "AC1009");
    g(9, "$INSUNITS"); g(70, "4");          // millimetres
    g(9, "$MEASUREMENT"); g(70, "1");       // metric
    g(9, "$EXTMIN"); gn(10, 0); gn(20, 0);
    g(9, "$EXTMAX"); gn(10, d.width); gn(20, d.height);
    g(9, "$LIMMIN"); gn(10, 0); gn(20, 0);
    g(9, "$LIMMAX"); gn(10, d.width); gn(20, d.height);
    g(9, "$LTSCALE"); gn(40, 1);
    g(0, "ENDSEC");

    g(0, "SECTION"); g(2, "TABLES");
    // Line types (ISO 128-2 at 0.25 mm: dash 3, gap 0.75; long dash 6, dot).
    g(0, "TABLE"); g(2, "LTYPE"); g(70, "3");
    auto ltype = [&](const char* name, const char* desc, std::initializer_list<double> pattern) {
        g(0, "LTYPE"); g(2, name); g(70, "0"); g(3, desc); g(72, "65"); g(73, QString::number(pattern.size()));
        double len = 0;
        for (double p : pattern) len += std::fabs(p);
        gn(40, len);
        for (double p : pattern) gn(49, p);
    };
    ltype("CONTINUOUS", "Solid line", {});
    ltype("DASHED", "ISO dashed __ __ __", {3, -0.75});
    ltype("CENTER", "ISO long-dash dotted ____ . ____", {6, -0.75, 0.25, -0.75});
    g(0, "ENDTAB");
    g(0, "TABLE"); g(2, "LAYER"); g(70, "8");
    auto layer = [&](const char* name, int color, const char* lt) {
        g(0, "LAYER"); g(2, name); g(70, "0"); g(62, QString::number(color)); g(6, lt);
    };
    layer("0", 7, "CONTINUOUS");
    layer("VISIBLE", 7, "CONTINUOUS");
    layer("HIDDEN", 8, "DASHED");
    layer("DIMENSIONS", 4, "CONTINUOUS");
    layer("CENTER", 1, "CENTER");
    layer("FRAME", 7, "CONTINUOUS");
    layer("TITLEBLOCK", 7, "CONTINUOUS");
    layer("TEXT", 7, "CONTINUOUS");
    g(0, "ENDTAB");
    g(0, "TABLE"); g(2, "STYLE"); g(70, "1");
    g(0, "STYLE"); g(2, "STANDARD"); g(70, "0"); gn(40, 0); gn(41, 1); gn(50, 0); g(71, "0"); gn(42, 2.5); g(3, "txt"); g(4, "");
    g(0, "ENDTAB");
    g(0, "ENDSEC");

    g(0, "SECTION"); g(2, "ENTITIES");
    // Arrowheads as SOLIDs (faces of a picture have no R12 entity: left out).
    for (const DrawingFill& f : d.fills) {
        if (f.layer == "FILL" || f.loops.empty() || f.loops[0].size() < 3 || f.loops[0].size() > 4) continue;
        const auto& L = f.loops[0];
        g(0, "SOLID"); g(8, QString::fromStdString(f.layer));
        // SOLID's corners go 1, 2, 4, 3.
        const Vec2 c[4] = {L[0], L[1], L.size() == 4 ? L[3] : L[2], L[2]};
        for (int i = 0; i < 4; ++i) {
            gn(10 + i, c[i].x);
            gn(20 + i, c[i].y);
            gn(30 + i, 0);
        }
    }
    for (const DrawingLine& l : d.lines) {
        if (l.pts.size() < 2) continue;
        const QString lay = QString::fromLatin1(lineLayer(l.kind));
        if (l.pts.size() == 2 && !l.closed) {
            g(0, "LINE"); g(8, lay);
            gn(10, l.pts[0].x); gn(20, l.pts[0].y); gn(30, 0);
            gn(11, l.pts[1].x); gn(21, l.pts[1].y); gn(31, 0);
            continue;
        }
        g(0, "POLYLINE"); g(8, lay); g(66, "1"); gn(10, 0); gn(20, 0); gn(30, 0); g(70, l.closed ? "1" : "0");
        for (const Vec2& p : l.pts) {
            g(0, "VERTEX"); g(8, lay); gn(10, p.x); gn(20, p.y); gn(30, 0);
        }
        g(0, "SEQEND"); g(8, lay);
    }
    for (const DrawingText& t : d.texts) {
        g(0, "TEXT"); g(8, QString::fromStdString(t.layer));
        gn(10, t.at.x); gn(20, t.at.y); gn(30, 0);
        gn(40, t.height);
        g(1, dxfText(t.text));
        if (t.angle != 0) gn(50, t.angle);
        g(7, "STANDARD");
        const int v = t.valign == 0 ? 0 : t.valign == 1 ? 2 : 3;
        if (t.halign != 0 || v != 0) {
            g(72, QString::number(t.halign));
            gn(11, t.at.x); gn(21, t.at.y); gn(31, 0);
            g(73, QString::number(v));
        }
    }
    g(0, "ENDSEC");
    g(0, "EOF");
    return o.toLatin1();
}

void paintDrawing(QPainter& p, const Drawing& d, const QRectF& target) {
    const double k = std::min(target.width() / d.width, target.height() / d.height);
    const double ox = target.x() + (target.width() - d.width * k) / 2, oy = target.y() + (target.height() - d.height * k) / 2;
    auto P = [&](const Vec2& v) { return QPointF(ox + v.x * k, oy + (d.height - v.y) * k); };
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(QRectF(ox, oy, d.width * k, d.height * k), Qt::white);
    for (const DrawingFill& f : d.fills) {
        QPainterPath path;
        path.setFillRule(Qt::OddEvenFill);
        for (const auto& L : f.loops) {
            if (L.empty()) continue;
            path.moveTo(P(L[0]));
            for (size_t i = 1; i < L.size(); ++i) path.lineTo(P(L[i]));
            path.closeSubpath();
        }
        p.fillPath(path, QColor::fromRgbF(f.color.r, f.color.g, f.color.b, f.color.a));
    }
    for (const DrawingLine& l : d.lines) {
        if (l.pts.size() < 2) continue;
        const double w = lineWidthMm(l.kind);
        QPen pen(Qt::black, std::max(w * k, 0.6));
        pen.setCapStyle(l.kind == LineKind::Hidden || l.kind == LineKind::Center ? Qt::FlatCap : Qt::RoundCap);
        pen.setJoinStyle(Qt::RoundJoin);
        // Dash patterns are in pen widths.
        if (l.kind == LineKind::Hidden) pen.setDashPattern({3 / w * (w * k) / pen.widthF(), 0.75 / w * (w * k) / pen.widthF()});
        if (l.kind == LineKind::Center)
            pen.setDashPattern({6 / w * (w * k) / pen.widthF(), 0.75 / w * (w * k) / pen.widthF(), 0.25 / w * (w * k) / pen.widthF(),
                                0.75 / w * (w * k) / pen.widthF()});
        p.setPen(pen);
        QPolygonF poly;
        for (const Vec2& v : l.pts) poly << P(v);
        if (l.closed) p.drawPolygon(poly);
        else p.drawPolyline(poly);
    }
    p.setPen(Qt::black);
    for (const DrawingText& t : d.texts) {
        QFont f(QString::fromLatin1(kFontFamily));
        f.setPixelSize(std::max(1, (int)std::lround(t.height / kCapRatio * k)));
        f.setBold(t.bold);
        p.setFont(f);
        const QFontMetricsF fm(f);
        const QString s = QString::fromStdString(t.text);
        const double w = fm.horizontalAdvance(s), cap = t.height * k;
        p.save();
        p.translate(P(t.at));
        p.rotate(-t.angle);
        const double dx = t.halign == 1 ? -w / 2 : t.halign == 2 ? -w : 0;
        const double dy = t.valign == 1 ? cap / 2 : t.valign == 2 ? cap : 0;
        p.drawText(QPointF(dx, dy), s);
        p.restore();
    }
    p.restore();
}

bool drawingsToPdf(const std::vector<Drawing>& sheets, const QString& path, QString* error) {
    if (sheets.empty()) {
        if (error) *error = QStringLiteral("nothing to write");
        return false;
    }
    QPdfWriter pdf(path);
    pdf.setResolution(1200);
    pdf.setPageSize(QPageSize(QSizeF(sheets[0].width, sheets[0].height), QPageSize::Millimeter));
    pdf.setPageMargins(QMarginsF(0, 0, 0, 0));
    pdf.setTitle(QString::fromStdString(sheets[0].title));
    pdf.setCreator(QStringLiteral("Forma"));
    QPainter p;
    if (!p.begin(&pdf)) {
        if (error) *error = QStringLiteral("cannot write ") + path;
        return false;
    }
    for (size_t i = 0; i < sheets.size(); ++i) {
        if (i > 0) {
            pdf.setPageSize(QPageSize(QSizeF(sheets[i].width, sheets[i].height), QPageSize::Millimeter));
            pdf.newPage();
        }
        paintDrawing(p, sheets[i], QRectF(0, 0, pdf.width(), pdf.height()));
    }
    p.end();
    return true;
}

bool drawingToPdf(const Drawing& d, const QString& path, QString* error) { return drawingsToPdf({d}, path, error); }

Drawing sideBySide(const std::vector<Drawing>& sheets, double gap) {
    if (sheets.size() == 1) return sheets[0];
    Drawing out;
    double x = 0;
    for (const Drawing& d : sheets) {
        if (out.title.empty()) out.title = d.title;
        const Vec2 o(x, 0);
        for (DrawingFill f : d.fills) {
            for (auto& L : f.loops)
                for (Vec2& q : L) q = q + o;
            out.fills.push_back(std::move(f));
        }
        for (DrawingLine l : d.lines) {
            for (Vec2& q : l.pts) q = q + o;
            out.lines.push_back(std::move(l));
        }
        for (DrawingText t : d.texts) {
            t.at = t.at + o;
            out.texts.push_back(std::move(t));
        }
        out.height = std::max(out.height, d.height);
        x += d.width + gap;
    }
    out.width = std::max(0.0, x - gap);
    return out;
}

QString sheetFileName(const QString& path, int index, int count) {
    if (count <= 1) return path;
    const QFileInfo fi(path);
    return fi.dir().filePath(QStringLiteral("%1-%2.%3").arg(fi.completeBaseName()).arg(index + 1).arg(fi.suffix()));
}

bool saveDrawings(const std::vector<Drawing>& sheets, const QString& path, QString* error, QStringList* written) {
    DrawingFormat f;
    if (!drawingFormatFor(path, f)) {
        if (error) *error = QStringLiteral("the file name must end in .svg, .dxf, .pdf or .png");
        return false;
    }
    if (sheets.empty()) {
        if (error) *error = QStringLiteral("nothing to write");
        return false;
    }
    if (f == DrawingFormat::Pdf || f == DrawingFormat::Dxf) {
        const bool ok = f == DrawingFormat::Pdf ? drawingsToPdf(sheets, path, error) : saveDrawing(sideBySide(sheets), path, error);
        if (ok && written) written->append(path);
        return ok;
    }
    for (int i = 0; i < (int)sheets.size(); ++i) {
        const QString p = sheetFileName(path, i, (int)sheets.size());
        if (!saveDrawing(sheets[i], p, error)) return false;
        if (written) written->append(p);
    }
    return true;
}

QImage drawingToImage(const Drawing& d, double ppm, bool white) {
    QImage img(std::max(1, (int)std::lround(d.width * ppm)), std::max(1, (int)std::lround(d.height * ppm)), QImage::Format_ARGB32_Premultiplied);
    img.fill(white ? Qt::white : Qt::transparent);
    QPainter p(&img);
    paintDrawing(p, d, QRectF(0, 0, img.width(), img.height()));
    return img;
}

bool drawingFormatFor(const QString& path, DrawingFormat& f) {
    const QString ext = QFileInfo(path).suffix().toLower();
    if (ext == QLatin1String("svg")) f = DrawingFormat::Svg;
    else if (ext == QLatin1String("dxf")) f = DrawingFormat::Dxf;
    else if (ext == QLatin1String("pdf")) f = DrawingFormat::Pdf;
    else if (ext == QLatin1String("png")) f = DrawingFormat::Png;
    else return false;
    return true;
}

bool saveDrawing(const Drawing& d, const QString& path, QString* error) {
    DrawingFormat f;
    if (!drawingFormatFor(path, f)) {
        if (error) *error = QStringLiteral("the file name must end in .svg, .dxf, .pdf or .png");
        return false;
    }
    if (f == DrawingFormat::Pdf) return drawingToPdf(d, path, error);
    if (f == DrawingFormat::Png) {
        if (drawingToImage(d, 300 / 25.4).save(path)) return true;
        if (error) *error = QStringLiteral("cannot write ") + path;
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error) *error = QStringLiteral("cannot write ") + path;
        return false;
    }
    file.write(f == DrawingFormat::Svg ? drawingToSvg(d) : drawingToDxf(d));
    return true;
}

} // namespace forma
