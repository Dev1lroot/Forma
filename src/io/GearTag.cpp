// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - a gear's parameters kept with its component (see GearTag.h).
#include "GearTag.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <algorithm>

namespace forma {

std::string withGearTag(const std::string& extra, const GearParams& p) {
    QJsonObject root = QJsonDocument::fromJson(QByteArray::fromStdString(extra)).object();
    QJsonObject g;
    g[QStringLiteral("kind")] = p.kind == GearKind::Rack    ? QStringLiteral("rack")
                                : p.kind == GearKind::Bevel ? QStringLiteral("bevel")
                                                            : QStringLiteral("spur");
    if (p.kind == GearKind::Bevel) g[QStringLiteral("mateTeeth")] = p.mateTeeth;
    g[QStringLiteral("module")] = p.module;
    g[QStringLiteral("teeth")] = p.teeth;
    g[QStringLiteral("pressureAngle")] = p.pressureAngle;
    g[QStringLiteral("faceWidth")] = p.faceWidth;
    g[QStringLiteral("bore")] = p.bore;
    g[QStringLiteral("rackHeight")] = p.rackHeight;
    g[QStringLiteral("backlash")] = p.backlash;
    if (p.toothDepth != 1) g[QStringLiteral("toothDepth")] = p.toothDepth;
    if (p.helixAngle != 0) g[QStringLiteral("helixAngle")] = p.helixAngle;
    root[QStringLiteral("formaGear")] = g;
    return QJsonDocument(root).toJson(QJsonDocument::Compact).toStdString();
}

bool gearFromComponent(const std::string& extra, const std::string& name, GearParams& out) {
    if (!extra.empty()) {
        const QJsonObject root = QJsonDocument::fromJson(QByteArray::fromStdString(extra)).object();
        QJsonObject g = root.value(QStringLiteral("formaGear")).toObject();
        if (g.isEmpty()) g = root.value(QStringLiteral("gnusketchGear")).toObject(); // saved before the rename to Forma
        if (!g.isEmpty() && g.value(QStringLiteral("module")).toDouble() > 0 && g.value(QStringLiteral("teeth")).toInt() > 0) {
            out = GearParams();
            const QString kind = g.value(QStringLiteral("kind")).toString();
            out.kind = kind == QLatin1String("rack") ? GearKind::Rack : kind == QLatin1String("bevel") ? GearKind::Bevel : GearKind::Spur;
            out.mateTeeth = g.value(QStringLiteral("mateTeeth")).toInt(0);
            out.module = g.value(QStringLiteral("module")).toDouble();
            out.teeth = g.value(QStringLiteral("teeth")).toInt();
            out.pressureAngle = g.value(QStringLiteral("pressureAngle")).toDouble(20);
            out.faceWidth = g.value(QStringLiteral("faceWidth")).toDouble(out.faceWidth);
            out.bore = g.value(QStringLiteral("bore")).toDouble(out.bore);
            out.rackHeight = g.value(QStringLiteral("rackHeight")).toDouble(0);
            out.backlash = g.value(QStringLiteral("backlash")).toDouble(0);
            out.toothDepth = std::clamp(g.value(QStringLiteral("toothDepth")).toDouble(1), 0.2, 1.5);
            out.helixAngle = std::clamp(g.value(QStringLiteral("helixAngle")).toDouble(0), -45.0, 45.0);
            return true;
        }
    }
    // Gears placed before the parameters were kept: their names say enough
    // (the pressure angle is taken as the usual 20°).
    static const QRegularExpression spur(QStringLiteral("^Spur Gear m([0-9.]+) z([0-9]+)")),
        rackName(QString::fromUtf8("^Gear Rack m([0-9.]+) \u00d7 ([0-9]+)"));
    const QString n = QString::fromStdString(name);
    QRegularExpressionMatch mt = spur.match(n);
    const bool isRack = !mt.hasMatch() && (mt = rackName.match(n)).hasMatch();
    if (!mt.hasMatch()) return false;
    out = GearParams();
    out.kind = isRack ? GearKind::Rack : GearKind::Spur;
    out.module = mt.captured(1).toDouble() * 0.001;
    out.teeth = mt.captured(2).toInt();
    return out.module > 0 && out.teeth > 0;
}

namespace {
QJsonObject extraObject(const std::string& extra) { return QJsonDocument::fromJson(QByteArray::fromStdString(extra)).object(); }
QJsonArray three(const Vec3& v) { return {v.x, v.y, v.z}; }
Vec3 three(const QJsonValue& j, const Vec3& def) {
    const QJsonArray a = j.toArray();
    return a.size() == 3 ? Vec3(a[0].toDouble(), a[1].toDouble(), a[2].toDouble()) : def;
}
} // namespace

PartAxis partAxis(const std::string& extra) {
    PartAxis p;
    if (extra.empty()) return p;
    const QJsonObject o = extraObject(extra).value(QStringLiteral("formaAxis")).toObject();
    p.base = three(o["base"], p.base);
    const Vec3 a = three(o["axis"], p.axis);
    if (a.length() > 1e-9) p.axis = a.normalized();
    return p;
}

bool threadFromComponent(const std::string& extra, ThreadTag& t) {
    if (extra.empty()) return false;
    const QJsonObject o = extraObject(extra).value(QStringLiteral("formaThread")).toObject();
    t = ThreadTag{o["lead"].toDouble(), o["radius"].toDouble(), std::clamp(o["flank"].toDouble(20), 0.0, 45.0), o["screw"].toBool()};
    return t.lead != 0 && t.radius > 0;
}

void tagGears(ModelState& st, const GearUpPlan& plan, const GearUpOptions& opt) {
    std::set<Id> tagged;
    for (const GearUpPart& P : plan.parts) {
        if (P.group < 0 || !tagged.insert(P.def).second) continue;
        std::string& extra = st.defs[P.def].extra;
        if (P.gear.teeth > 0) extra = withGearTag(extra, P.gear);
        QJsonObject root = extraObject(extra);
        root["formaAxis"] = QJsonObject{{"base", three(P.shape.base)}, {"axis", three(P.shape.axis)}};
        const bool screw = P.role == GearRole::LeadScrew;
        if (P.starts > 0 && (screw || P.role == GearRole::Worm)) {
            // (in the component's own size; a mirrored placement shows the other hand)
            const double hand = opt.leftHand != P.mirrored ? -1 : 1;
            root["formaThread"] = QJsonObject{{"lead", hand * P.lead / P.axialScale},
                                              {"radius", (screw ? P.radius - P.pitch / 4 : P.radius) / P.scale},
                                              {"flank", screw ? 15.0 : opt.pressureAngle},
                                              {"screw", screw}};
        } else {
            root.remove(QStringLiteral("formaThread"));
        }
        extra = QJsonDocument(root).toJson(QJsonDocument::Compact).toStdString();
    }
}

} // namespace forma
