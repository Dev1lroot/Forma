// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MechanismIo.h"

#include "core/Ballistics.h"
#include "core/Components.h"
#include "core/Solids.h"
#include "io/GearTag.h"

#include <QJsonArray>
#include <QJsonDocument>

#include <algorithm>
#include <cmath>

namespace forma {

namespace {

bool fail(QString* error, const QString& why) {
    if (error) *error = why;
    return false;
}
double deg(double r) { return r * 180 / kPi; }
bool vec(const QJsonValue& j, Vec3& out) {
    const QJsonArray a = j.toArray();
    if (a.size() != 3 || !a[0].isDouble() || !a[1].isDouble() || !a[2].isDouble()) return false;
    out = Vec3(a[0].toDouble(), a[1].toDouble(), a[2].toDouble());
    return true;
}
using Table = std::vector<std::pair<double, double>>;
bool points(const QJsonValue& j, Table& out) {
    out.clear();
    for (const QJsonValue& v : j.toArray()) {
        const QJsonArray a = v.toArray();
        if (a.size() != 2 || !a[0].isDouble() || !a[1].isDouble()) return false;
        out.emplace_back(a[0].toDouble(), a[1].toDouble());
    }
    return !out.empty();
}
MechMaterial material(const QJsonObject& j) {
    MechMaterial m;
    m.youngs = j["youngs"].toDouble(m.youngs), m.poisson = j["poisson"].toDouble(m.poisson);
    return m;
}

// The component's volume, and its second moment about a line, both in the model.
bool massOf(const ModelState& st, Id instance, const Vec3& origin, const Vec3& dir, double& volume, double& moment) {
    volume = moment = 0;
    for (const PlacedInstance& p : placedInstances(st)) {
        if (p.root != instance || p.def == kNone || st.defs[p.def].mesh.faces.empty()) continue;
        animus::Mesh placed;
        appendMesh(placed, st.defs[p.def].mesh, p.xf);
        double v = 0, i = 0;
        if (!solidMoment(placed, origin, dir, v, i)) return false;
        volume += v, moment += i;
    }
    return volume > 0;
}

// A gear or a thread of the model, where it stands.
struct Toothed {
    int axis = -1;
    bool gear = false, thread = false;
    GearParams g;
    ThreadTag t;
    Vec3 base, dir;        // of its own axis (a rack: its middle at the pitch line, and the way its teeth follow each other)
    Vec3 across;           // a rack: from its pitch line towards the teeth
    double along = 1, scale = 1;
    double z0 = 0, z1 = 0; // where it is along `dir` from the base (gears)
};

} // namespace

bool mechanismFromJson(const ModelState& st, const QJsonObject& j, MechanismSetup& S, QString* error) {
    S = MechanismSetup();
    if (st.editing != kNone) return fail(error, QStringLiteral("close the open component first"));
    const QJsonArray axes = j["axes"].toArray();
    const bool gravity = j["gravity"].toBool(false);
    const double density = j["density"].toDouble(7850);
    if (axes.size() > 256) return fail(error, QStringLiteral("too many axes"));
    std::vector<Toothed> toothed;
    for (int i = 0; i < axes.size(); ++i) {
        const QJsonObject a = axes[i].toObject();
        MechAxis A;
        MechanismSetup::Part P;
        const Id inst = a.contains("instance") ? a["instance"].toInt(-2) : kNone;
        Mat4 xf;
        const ComponentDef* def = nullptr;
        if (inst != kNone) {
            if (inst < 0 || inst >= (Id)st.instances.size() || !st.instances[inst].alive || st.instances[inst].parent != kNone)
                return fail(error, QStringLiteral("axis %1: no such component at the top of the model").arg(i));
            P.instance = inst;
            xf = instanceWorldXf(st, inst);
            def = &st.defs[st.instances[inst].def];
        }
        Toothed T;
        PartAxis own;
        if (def) {
            T.gear = gearFromComponent(def->extra, def->name, T.g);
            T.thread = threadFromComponent(def->extra, T.t);
            own = partAxis(def->extra);
        }
        const bool rack = T.gear && T.g.kind == GearKind::Rack;
        A.slides = a["slides"].toBool(rack);
        A.name = a["name"].toString(def ? QString::fromStdString(def->name) : QStringLiteral("axis %1").arg(i)).toStdString();
        const QString name = QString::fromStdString(A.name);
        P.origin = xf.transformPoint(own.base);
        P.dir = xf.transformDir(rack ? Vec3(1, 0, 0) : own.axis).normalized();
        if (a.contains("origin") && !vec(a["origin"], P.origin)) return fail(error, name + QStringLiteral(": origin: [x, y, z]"));
        if (a.contains("axis") && (!vec(a["axis"], P.dir) || P.dir.length() < 1e-9)) return fail(error, name + QStringLiteral(": axis: [x, y, z]"));
        P.dir = P.dir.normalized();

        double mass = 0, inertia = 0, volume = 0, moment = 0;
        const bool given = a["inertia"].isDouble();
        if (inst != kNone && (!given || gravity) && massOf(st, inst, P.origin, P.dir, volume, moment)) {
            const double rho = a["density"].toDouble(density);
            mass = rho * volume, inertia = rho * moment;
            if (a["mass"].isDouble()) inertia *= a["mass"].toDouble() / mass, mass = a["mass"].toDouble();   // (weighed: spread the same)
        } else {
            mass = a["mass"].toDouble();
        }
        A.inertia = given ? a["inertia"].toDouble() : A.slides ? mass : inertia;
        if (!(A.inertia > 0))
            return fail(error, name + (inst != kNone ? QStringLiteral(": it is not a closed solid, so its mass is unknown: give its mass (a slide) or inertia")
                                                     : QStringLiteral(": give its mass (a slide) or inertia")));
        A.x = a["x"].toDouble(), A.v = a["v"].toDouble();
        if (a["min"].isDouble()) A.min = a["min"].toDouble();
        if (a["max"].isDouble()) A.max = a["max"].toDouble();
        A.friction = a["friction"].toDouble(), A.viscous = a["viscous"].toDouble(), A.load = a["load"].toDouble();
        A.stopStiffness = a["stopStiffness"].toDouble();
        if (gravity && A.slides) A.load += (mass > 0 ? mass : A.inertia) * -9.80665 * P.dir.z;

        if (T.gear || T.thread) {
            T.axis = i;
            T.scale = xf.transformDir(std::fabs(own.axis.z) > 0.9 ? Vec3(1, 0, 0) : Vec3(0, 0, 1).cross(own.axis).normalized()).length();
            T.along = xf.transformDir(own.axis).length();
            const Vec3 e0 = xf.transformDir(Vec3(1, 0, 0)), e1 = xf.transformDir(Vec3(0, 1, 0)), e2 = xf.transformDir(Vec3(0, 0, 1));
            const bool mirrored = e0.cross(e1).dot(e2) < 0;
            if (mirrored) T.t.lead = -T.t.lead;
            T.base = xf.transformPoint(own.base), T.dir = xf.transformDir(own.axis).normalized();
            if (rack) {
                const double hp = T.g.rackHeight > 0 ? T.g.rackHeight : 3 * T.g.module;
                T.base = xf.transformPoint(Vec3(0, (hp - T.g.module) / 2, 0));
                T.across = xf.transformDir(Vec3(0, 1, 0)).normalized();
            }
            T.z1 = T.g.faceWidth * T.along;
            Vec3 mn, mx;
            if (!rack && T.gear && T.g.kind == GearKind::Spur && def->extra.find("formaAxis") != std::string::npos) {
                // (made from a part: how long that is)
                bool any = false;
                definitionBounds(st, st.instances[inst].def, mn, mx, any);
                double lo = 1e300, hi = -1e300;
                for (int c = 0; any && c < 8; ++c) {
                    const Vec3 q(c & 1 ? mx.x : mn.x, c & 2 ? mx.y : mn.y, c & 4 ? mx.z : mn.z);
                    const double z = (xf.transformPoint(q) - T.base).dot(T.dir);
                    lo = std::min(lo, z), hi = std::max(hi, z);
                }
                if (any) T.z0 = lo, T.z1 = hi;
            }
            toothed.push_back(T);
        }
        S.m.axes.push_back(A);
        S.parts.push_back(P);
    }

    auto ref = [&](const QJsonValue& v, int& out) {   // a number, a name, or nothing (the frame)
        out = -1;
        if (v.isUndefined() || v.isNull() || v.toString() == QLatin1String("frame")) return true;
        if (v.isDouble()) return out = v.toInt(-2), out >= -1 && out < (int)S.m.axes.size();
        for (size_t i = 0; i < S.m.axes.size(); ++i)
            if (v.toString().toStdString() == S.m.axes[i].name) return out = (int)i, true;
        return false;
    };
    auto named = [](const QJsonObject& o, const char* what, size_t n) { return o["name"].toString(QStringLiteral("%1 %2").arg(QLatin1String(what)).arg(n + 1)).toStdString(); };
    auto noAxis = [&](const std::string& name) { return fail(error, QString::fromStdString(name) + QStringLiteral(": it names an axis that is not there")); };

    // ---- what meshes ----
    const double tooth = j["toothFriction"].toDouble(0.06), threadMu = j["threadFriction"].toDouble(0.1);
    auto add = [&](MechMesh e, MechanismSetup::Mesh M, int a, int b) {
        e.name = S.m.axes[size_t(a)].name + " - " + S.m.axes[size_t(b)].name;
        M.ratio = e.normalB != 0 ? -e.normalA / e.normalB : 0;
        S.m.meshes.push_back(std::move(e));
        S.meshes.push_back(std::move(M));
    };
    const MechMaterial steel = material(j);
    if (j["mesh"].toBool(true)) {
        // which way a part's surface goes at a point, for its axis turning (or sliding) forwards
        auto moves = [&](int axis, const Vec3& at) {
            const auto& P = S.parts[size_t(axis)];
            return S.m.axes[size_t(axis)].slides ? P.dir : P.dir.cross(at - P.origin);
        };
        for (size_t x = 0; x < toothed.size(); ++x)
            for (size_t y = x + 1; y < toothed.size(); ++y) {
                Toothed A = toothed[x], B = toothed[y];
                if (S.parts[size_t(A.axis)].instance == S.parts[size_t(B.axis)].instance) continue;
                // a worm and its wheel
                if ((B.thread && !B.t.screw && A.gear) && !(A.thread && !A.t.screw)) std::swap(A, B);
                if (A.thread && !A.t.screw && B.gear && B.g.kind == GearKind::Spur && std::fabs(A.dir.dot(B.dir)) < 0.05) {
                    const Vec3 n = A.dir.cross(B.dir).normalized();
                    WormParams w;
                    w.lead = A.t.lead * A.along, w.wormRadius = A.t.radius * A.scale, w.wheelRadius = B.g.module * B.g.teeth / 2 * B.scale;
                    const double apart = (B.base - A.base).dot(n), mod = B.g.module * B.scale;
                    if (std::fabs(std::fabs(apart) - w.wormRadius - w.wheelRadius) > mod) continue;
                    if (S.m.axes[size_t(A.axis)].slides || S.m.axes[size_t(B.axis)].slides) continue;
                    w.pressureAngle = A.t.flank, w.friction = j["wormFriction"].toDouble(0.08);
                    w.stiffness = 14e9 * steel.youngs / 206e9 * std::min(2 * w.wormRadius, B.z1 - B.z0);
                    w.backlash = B.g.backlash * B.scale;
                    // where they touch, and which way the wheel's rim goes there: a right-hand worm turning forwards draws it back
                    const Vec3 mid = B.base + B.dir * (A.base - B.base).dot(B.dir);
                    const Vec3 rim = moves(B.axis, mid - n * (apart > 0 ? w.wheelRadius : -w.wheelRadius));
                    const double way = S.parts[size_t(A.axis)].dir.dot(A.dir) > 0 ? 1 : -1;
                    MechMesh e;
                    MechanismSetup::Mesh M;
                    M.kind = QStringLiteral("worm");
                    std::string why;
                    if (!wormMesh(w, A.axis, B.axis, e, &M.selfLocking, &why)) return fail(error, QString::fromStdString(why));
                    const double sign = -way * (rim.dot(A.dir) > 0 ? 1 : -1);
                    e.normalB *= sign, e.slideB *= sign;
                    add(e, M, A.axis, B.axis);
                    continue;
                }
                if (!A.gear || !B.gear) continue;
                if (A.g.kind == GearKind::Rack) std::swap(A, B);
                if (A.g.kind == GearKind::Rack || A.g.kind != (B.g.kind == GearKind::Rack ? GearKind::Spur : B.g.kind)) continue;
                const double mA = A.g.module * A.scale, mB = B.g.module * B.scale;
                if (std::fabs(mA - mB) > 1e-3 * mA || std::fabs(A.g.pressureAngle - B.g.pressureAngle) > 0.01) continue;
                GearPairParams p;
                p.module = mA, p.teethA = A.g.teeth, p.teethB = B.g.teeth;
                p.pressureAngle = A.g.pressureAngle, p.helixAngle = A.g.helixAngle;
                p.toothDepth = std::min(A.g.toothDepth, B.g.toothDepth);
                p.thinning = (A.g.backlash + B.g.backlash) * A.scale;
                p.friction = tooth, p.materialA = p.materialB = steel;
                if (p.helixAngle != 0) p.pressureAngle = deg(std::atan(std::tan(A.g.pressureAngle * kPi / 180) / std::cos(p.helixAngle * kPi / 180)));
                Vec3 touch;
                if (B.g.kind == GearKind::Rack) {
                    if (S.m.axes[size_t(A.axis)].slides || !S.m.axes[size_t(B.axis)].slides || std::fabs(A.dir.dot(B.dir)) < 0.999) continue;
                    p.centreDistance = (A.base - B.base).dot(B.across);
                    if (std::fabs(p.centreDistance - mA * p.teethA / 2) > 0.6 * mA) continue;
                    p.teethB = 0;
                    touch = A.base - B.across * (mA * p.teethA / 2);
                    const Vec3 ends = B.across.cross(B.dir);
                    if (std::fabs((touch - B.base).dot(ends)) > kPi * mA * B.g.teeth / 2) continue;
                } else if (S.m.axes[size_t(A.axis)].slides || S.m.axes[size_t(B.axis)].slides) {
                    continue;
                } else if (A.g.kind == GearKind::Bevel) {
                    const BevelGeometry a = bevelGeometry(A.g), b = bevelGeometry(B.g);
                    const Vec3 tip = A.base + A.dir * (a.apexHeight * A.along), tipB = B.base + B.dir * (b.apexHeight * B.along);
                    if ((tip - tipB).length() > 0.3 * mA || std::fabs(A.dir.dot(B.dir)) > 0.01 || A.g.mateTeeth != B.g.teeth) continue;
                    // taken as the pair of spur gears they are in the middle of their teeth
                    const double share = 1 - a.faceWidth / (2 * a.coneDistance);
                    p.module *= share, p.faceWidth = a.faceWidth * A.scale, p.thinning *= share;
                    touch = tip - A.dir * (std::cos(a.coneAngle) * a.coneDistance * share * A.scale) - B.dir * (std::sin(a.coneAngle) * a.coneDistance * share * A.scale);
                } else {
                    if (std::fabs(A.dir.dot(B.dir)) < 0.999 || std::fabs(A.g.helixAngle + B.g.helixAngle) > 0.01) continue;
                    const Vec3 to = B.base - A.base, flat = to - A.dir * to.dot(A.dir);
                    p.centreDistance = flat.length();
                    if (std::fabs(p.centreDistance - mA * (p.teethA + p.teethB) / 2) > 0.6 * mA) continue;
                    touch = A.base + flat.normalized() * (mA * p.teethA / 2);
                }
                if (B.g.kind != GearKind::Bevel) {   // the width both share
                    const double s = A.dir.dot(B.dir) > 0 ? 1 : -1, from = (B.base - A.base).dot(A.dir), b0 = from + s * B.z0, b1 = from + s * B.z1;
                    p.faceWidth = std::min(A.z1, std::max(b0, b1)) - std::max(A.z0, std::min(b0, b1));
                    if (p.faceWidth <= 1e-6) continue;
                }
                MechMesh e;
                MechanismSetup::Mesh M;
                M.kind = QStringLiteral("gears"), M.p = p;
                std::string why;
                // a hair too close is how drawn gears stand (rounded numbers): the exact distance then
                bool ok = gearMesh(p, A.axis, B.axis, e, &M.info, &why);
                if (!ok && p.centreDistance > 0 && M.info.backlash < 0 && M.info.backlash > -0.002 * mA) M.p.centreDistance = 0, ok = gearMesh(M.p, A.axis, B.axis, e, &M.info, &why);
                const QString both = QString::fromStdString(S.m.axes[size_t(A.axis)].name + " - " + S.m.axes[size_t(B.axis)].name);
                if (!ok) return fail(error, both + QStringLiteral(": ") + QString::fromStdString(why));
                // positive axes: do their surfaces go the same way where they touch?
                const double same = moves(A.axis, touch).dot(moves(B.axis, touch)) > 0 ? -1 : 1;
                e.normalB *= same, e.slideB *= same;
                if (M.info.backlash == 0) S.notes << both + QStringLiteral(": no play between the teeth; real gears need some");
                if (M.info.contactRatio < 1.2) S.notes << both + QStringLiteral(": contact ratio %1, under the usual 1.2").arg(M.info.contactRatio, 0, 'f', 2);
                add(e, M, A.axis, B.axis);
            }
    }
    for (const QJsonValue& v : j["screws"].toArray()) {
        const QJsonObject o = v.toObject();
        int a, b;
        const std::string name = named(o, "screw", S.m.meshes.size());
        if (!ref(o["screw"], a) || !ref(o["nut"], b) || a < 0 || b < 0) return noAxis(name);
        if (S.m.axes[size_t(a)].slides || !S.m.axes[size_t(b)].slides) return fail(error, QString::fromStdString(name) + QStringLiteral(": the screw turns and the nut slides"));
        ThreadTag t;
        double scale = 1;
        for (const Toothed& T : toothed)
            if (T.axis == a && T.thread) t = T.t, t.lead *= T.along, scale = T.scale;
        const double lead = o["lead"].toDouble(t.lead), radius = o["radius"].toDouble(t.radius * scale);
        MechMesh e;
        MechanismSetup::Mesh M;
        M.kind = QStringLiteral("screw");
        std::string why;
        if (!screwMesh(lead, radius, o["flank"].toDouble(t.flank), o["friction"].toDouble(threadMu), o["stiffness"].toDouble(5e7), o["backlash"].toDouble(0), a, b, e, &M.selfLocking, &why))
            return fail(error, QString::fromStdString(name + ": " + why));
        // a right-hand screw turning forwards, held where it is, draws the nut back along its axis
        const double way = S.parts[size_t(a)].dir.dot(S.parts[size_t(b)].dir) >= 0 ? -1 : 1;
        e.normalB *= way, e.slideB *= way;
        add(e, M, a, b);
        S.m.meshes.back().name = name;
    }

    // ---- springs, profiles, screwed joints, motors ----
    for (const QJsonValue& v : j["springs"].toArray()) {
        const QJsonObject o = v.toObject();
        MechSpring e;
        e.name = named(o, "spring", S.m.springs.size());
        if (!ref(o["a"], e.a) || !ref(o["b"], e.b)) return noAxis(e.name);
        e.perA = o["perA"].toDouble(1), e.perB = o["perB"].toDouble(-1);
        e.rate = o["rate"].toDouble(), e.free = o["free"].toDouble(), e.length = o["length"].toDouble(e.free);
        e.solid = o["solid"].toDouble(), e.damping = o["damping"].toDouble(), e.pushOnly = o["pushOnly"].toBool();
        if (o.contains("coil")) {   // (from its wire: {wire, diameter, coils, free})
            const QJsonObject c = o["coil"].toObject();
            CoilSpring s;
            s.wire = c["wire"].toDouble(), s.diameter = c["diameter"].toDouble(), s.coils = c["coils"].toDouble(), s.free = c["free"].toDouble(e.free), s.material = material(c);
            CoilSpringInfo i;
            std::string why;
            if (!coilSpring(s, i, &why)) return fail(error, QString::fromStdString(e.name + ": " + why));
            e.rate = i.rate, e.free = s.free, e.solid = i.solid;
            if (!o.contains("length")) e.length = e.free;
            if (i.buckles) S.notes << QString::fromStdString(e.name) + QStringLiteral(": longer than 4 times its diameter, it may buckle: guide it");
        }
        S.m.springs.push_back(e);
    }
    for (const QJsonValue& v : j["cams"].toArray()) {
        const QJsonObject o = v.toObject();
        MechCam e;
        e.name = named(o, "profile", S.m.cams.size());
        if (!ref(o["a"], e.a) || !ref(o["b"], e.b)) return noAxis(e.name);
        if (!points(o["profile"], e.profile)) return fail(error, QString::fromStdString(e.name) + QStringLiteral(": profile: [[x, height], ...]"));
        e.period = o["period"].toDouble(), e.radius = o["radius"].toDouble(1);
        e.stiffness = o["stiffness"].toDouble(e.stiffness), e.friction = o["friction"].toDouble(e.friction), e.damping = o["damping"].toDouble(e.damping);
        S.m.cams.push_back(e);
    }
    for (const QJsonValue& v : j["bolts"].toArray()) {
        const QJsonObject o = v.toObject();
        MechBolt e;
        e.name = named(o, "screwed joint", S.m.bolts.size());
        if (!ref(o["a"], e.a) || !ref(o["b"], e.b)) return noAxis(e.name);
        QJsonObject info;
        if (!boltedJointFromJson(o, info, error)) return false;
        const double count = std::clamp(o["count"].toInt(1), 1, 1000);   // (so many alike, side by side)
        e.preload = count * info["preload"].toDouble(), e.yieldLoad = count * info["yieldLoad"].toDouble();
        e.boltStiffness = count * info["boltStiffness"].toDouble(), e.clampStiffness = count * info["clampStiffness"].toDouble();
        S.m.bolts.push_back(e);
    }
    for (const QJsonValue& v : j["drives"].toArray()) {
        const QJsonObject o = v.toObject();
        MechDrive e;
        e.name = named(o, "drive", S.m.drives.size());
        if (!ref(o["axis"], e.axis) || e.axis < 0) return noAxis(e.name);
        const QString kind = o["kind"].toString(o.contains("rpm") ? "speed" : "force");
        if (kind == "speed") e.kind = MechDrive::Speed;
        else if (kind == "position") e.kind = MechDrive::Position;
        else if (kind != "force") return fail(error, QStringLiteral("kind: force, speed or position"));
        const double value = o.contains("rpm") ? o["rpm"].toDouble() * 2 * kPi / 60 : o["value"].toDouble(), start = std::max(0.0, o["ramp"].toDouble());
        if (o.contains("table")) {
            if (!points(o["table"], e.table)) return fail(error, QString::fromStdString(e.name) + QStringLiteral(": table: [[seconds, value], ...]"));
        } else if (start > 0) {
            e.table = {{0, e.kind == MechDrive::Position ? S.m.axes[size_t(e.axis)].x : 0}, {start, value}};
        } else {
            e.table = {{0, value}};
        }
        e.limit = o["limit"].toDouble();
        S.m.drives.push_back(e);
    }
    S.o.duration = j["duration"].toDouble(1);
    S.o.sample = j["sample"].toDouble(S.o.duration / 500);
    S.o.tolerance = j["tolerance"].toDouble(S.o.tolerance);
    return true;
}

QJsonObject mechanismResult(const MechanismSetup& S, const MechResult& R) {
    auto name = [](const std::string& s) { return QString::fromStdString(s); };
    // (at most some 1000 points of each: a long run is thinned)
    const size_t step = std::max<size_t>(1, (R.samples.size() + 999) / 1000);
    auto column = [&](auto get) {
        QJsonArray a;
        for (size_t i = 0; i < R.samples.size(); i += step) a.append(get(R.samples[i]));
        return a;
    };
    QJsonArray axes, meshes, springs, cams, bolts, drives, notes;
    for (size_t i = 0; i < S.m.axes.size(); ++i)
        axes.append(QJsonObject{{"name", name(S.m.axes[i].name)}, {"instance", S.parts[i].instance}, {"slides", S.m.axes[i].slides}, {"inertia", S.m.axes[i].inertia},
                                {"x", column([i](const MechSample& s) { return s.x[i]; })}, {"v", column([i](const MechSample& s) { return s.v[i]; })},
                                {"stopPeak", R.stopPeak[i]}});
    for (size_t i = 0; i < S.m.meshes.size(); ++i) {
        const auto& M = S.meshes[i];
        QJsonObject o{{"name", name(S.m.meshes[i].name)}, {"kind", M.kind}, {"ratio", M.ratio}, {"backlash", S.m.meshes[i].backlash},
                      {"force", column([i](const MechSample& s) { return s.mesh[i]; })}, {"peak", R.meshPeak[i]}};
        if (M.kind == QLatin1String("gears")) {
            const GearStress st = gearStress(M.p, R.meshPeak[i]);
            o["contactRatio"] = M.info.contactRatio, o["efficiency"] = M.info.efficiency, o["workingAngle"] = M.info.workingAngle;
            o["bendingStress"] = st.bending, o["contactStress"] = st.contact;   // (at the peak)
        } else {
            o["selfLocking"] = M.selfLocking;
        }
        meshes.append(o);
    }
    auto forces = [&](QJsonArray& out, const auto& elements, auto of, const std::vector<double>& peak) {
        for (size_t i = 0; i < elements.size(); ++i)
            out.append(QJsonObject{{"name", name(elements[i].name)}, {"force", column([&, i](const MechSample& s) { return of(s)[i]; })}, {"peak", peak[i]}});
    };
    forces(springs, S.m.springs, [](const MechSample& s) -> const std::vector<double>& { return s.spring; }, R.springPeak);
    forces(cams, S.m.cams, [](const MechSample& s) -> const std::vector<double>& { return s.cam; }, R.camPeak);
    forces(bolts, S.m.bolts, [](const MechSample& s) -> const std::vector<double>& { return s.bolt; }, R.boltPeak);
    forces(drives, S.m.drives, [](const MechSample& s) -> const std::vector<double>& { return s.drive; }, R.drivePeak);
    for (int i = 0; i < bolts.size(); ++i) {
        QJsonObject o = bolts[i].toObject();
        o["opened"] = bool(R.boltOpened[size_t(i)]), o["yielded"] = bool(R.boltYielded[size_t(i)]);
        bolts[i] = o;
    }
    for (const QString& n : S.notes) notes.append(n);
    if (!R.complete) notes.append(QStringLiteral("It was stopped before the end: it takes too long (a shorter time, or a larger tolerance)."));
    return {{"time", column([](const MechSample& s) { return s.t; })}, {"axes", axes}, {"meshes", meshes}, {"springs", springs}, {"cams", cams}, {"bolts", bolts},
            {"drives", drives}, {"driveWork", R.driveWork}, {"frictionLoss", R.frictionLoss}, {"steps", double(R.steps)}, {"complete", R.complete}, {"notes", notes}};
}

double timelineSample(const ModelState& st, double slow) { return 1 / (std::max(1.0, st.timeline.fps) * std::max(1e-6, slow)); }

bool mechanismToTimeline(ModelState& st, const MechanismSetup& S, const MechResult& R, double slow, QString* error) {
    if (st.editing != kNone) return fail(error, QStringLiteral("close the open component first"));
    if (R.samples.size() > 5000) return fail(error, QStringLiteral("more than 5000 frames: a shorter time, or less slow motion"));
    std::map<Id, std::vector<size_t>> of;
    for (size_t i = 0; i < S.parts.size(); ++i)
        if (S.parts[i].instance != kNone) of[S.parts[i].instance].push_back(i);
    if (of.empty()) return fail(error, QStringLiteral("none of its axes is a component of the model"));
    Timeline& tl = st.timeline;
    int last = 1;
    for (const auto& [inst, axes] : of) {
        auto it = std::find_if(tl.layers.begin(), tl.layers.end(), [&, inst = inst](const TimelineLayer& l) { return l.kind == TimelineLayer::Instance && l.target == inst; });
        if (it != tl.layers.end() && it->locked) return fail(error, QStringLiteral("the layer %1 is locked").arg(QString::fromStdString(it->name)));
        if (it == tl.layers.end()) {
            TimelineLayer l;
            l.target = inst, l.name = st.defs[st.instances[inst].def].name;
            it = tl.layers.insert(tl.layers.end(), std::move(l));
        }
        it->keys.clear();
        const Mat4 at = st.instances[inst].xf;
        for (size_t k = 0; k < R.samples.size(); ++k) {
            TimelineKey key;
            key.frame = 1 + int(std::lround(R.samples[k].t * slow * tl.fps));
            if (!it->keys.empty() && it->keys.back().frame >= key.frame) continue;
            Mat4 move;
            for (size_t i : axes) {   // (from where it stands now, which is where the run begins)
                const auto& P = S.parts[i];
                const double x = R.samples[k].x[i] - R.samples[0].x[i];
                move = move * (S.m.axes[i].slides ? Mat4::translation(P.dir * x) : Mat4::translation(P.origin) * Mat4::rotation(P.dir, x) * Mat4::translation(P.origin * -1.0));
                // (whole turns between two frames too, when it only turns)
                if (axes.size() == 1 && !S.m.axes[i].slides && k)
                    if (const double by = R.samples[k].x[i] - R.samples[k - 1].x[i]; std::fabs(by) > 1e-9) key.turns = {HandTurn{P.dir, P.origin, by}};
            }
            key.xf = move * at;
            last = std::max(last, key.frame);
            it->keys.push_back(std::move(key));
        }
    }
    tl.length = std::max(tl.length, last);
    return true;
}

QJsonObject modelMechanism(const ModelState& st) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(st.extra)).object()["formaMechanism"].toObject();
}
void setModelMechanism(ModelState& st, const QJsonObject& j) {
    QJsonObject root = QJsonDocument::fromJson(QByteArray::fromStdString(st.extra)).object();
    if (j.isEmpty()) root.remove(QStringLiteral("formaMechanism"));
    else root["formaMechanism"] = j;
    st.extra = root.isEmpty() ? std::string() : QJsonDocument(root).toJson(QJsonDocument::Compact).toStdString();
}

bool flightFromJson(const QJsonObject& j, QJsonObject& result, QString* error) {
    ShotParams p;
    Projectile& b = p.projectile;
    b.mass = j["mass"].toDouble(b.mass), b.diameter = j["diameter"].toDouble(b.diameter);
    const QString drag = j["drag"].toString("G1");
    if (drag == "G1") b.curve = DragCurve::G1;
    else if (drag == "G7") b.curve = DragCurve::G7;
    else if (drag == "constant") b.curve = DragCurve::Constant;
    else if (drag == "table") b.curve = DragCurve::Table;
    else return fail(error, QStringLiteral("drag: G1, G7, constant or table"));
    if (b.curve == DragCurve::Constant) b.coefficient = j["cd"].toDouble(0.47);
    else if (b.curve == DragCurve::Table) {
        if (!points(j["table"], b.table)) return fail(error, QStringLiteral("table: [[Mach, Cd], ...]"));
    } else {
        b.coefficient = j["bc"].toDouble(0) * kBallisticLbIn2;
    }
    const QJsonObject air = j["air"].toObject();
    p.air.altitude = air["altitude"].toDouble(0), p.air.temperature = air["temperature"].toDouble(-1000);
    p.air.pressure = air["pressure"].toDouble(0), p.air.humidity = air["humidity"].toDouble(0);
    p.speed = j["speed"].toDouble(p.speed), p.elevation = j["elevation"].toDouble(0), p.height = j["height"].toDouble(0);
    if (j.contains("wind") && !vec(j["wind"], p.wind)) return fail(error, QStringLiteral("wind: [along, to the left, up] in m/s, where it blows to"));
    if (j.contains("latitude")) p.earthTurns = true, p.latitude = j["latitude"].toDouble(), p.azimuth = j["azimuth"].toDouble();
    p.maxRange = j["maxRange"].toDouble(p.maxRange), p.every = j["every"].toDouble(0), p.groundZ = j["ground"].toDouble(0);
    std::string why;
    if (j.contains("reach")) {   // aimed at a point: {range, height}
        const QJsonObject r = j["reach"].toObject();
        if (!elevationFor(p, r["range"].toDouble(), r["height"].toDouble(p.height), p.elevation, &why)) return fail(error, QString::fromStdString(why));
    }
    ShotResult r;
    if (!simulateShot(p, r, &why)) return fail(error, QString::fromStdString(why));
    QJsonArray pts;
    for (const ShotPoint& q : r.points)
        pts.append(QJsonObject{{"t", q.t}, {"pos", QJsonArray{q.pos.x, q.pos.y, q.pos.z}}, {"speed", q.speed}, {"mach", q.mach}, {"energy", q.energy}});
    result = {{"elevation", p.elevation}, {"points", pts}, {"apex", r.apex}, {"landed", r.landed}, {"range", r.points.back().pos.x}, {"time", r.points.back().t}};
    return true;
}

bool coilSpringFromJson(const QJsonObject& j, QJsonObject& result, QString* error) {
    CoilSpring s;
    s.wire = j["wire"].toDouble(s.wire), s.diameter = j["diameter"].toDouble(s.diameter), s.coils = j["coils"].toDouble(s.coils), s.free = j["free"].toDouble(s.free);
    s.density = j["density"].toDouble(s.density), s.material = material(j);
    CoilSpringInfo i;
    std::string why;
    if (!coilSpring(s, i, &why)) return fail(error, QString::fromStdString(why));
    const double closed = i.rate * (s.free - i.solid);
    result = {{"rate", i.rate}, {"solid", i.solid}, {"mass", i.mass}, {"surge", i.surge}, {"buckles", i.buckles}, {"solidForce", closed}, {"solidStress", coilSpringStress(s, closed)}};
    if (j["length"].isDouble()) {
        const double F = i.rate * (s.free - j["length"].toDouble());
        result["force"] = F, result["stress"] = coilSpringStress(s, F);
    }
    return true;
}

bool boltedJointFromJson(const QJsonObject& j, QJsonObject& result, QString* error) {
    BoltedJointParams p;
    if (j.contains("size")) {
        const int i = metricSizeIndex(j["size"].toString().toStdString());
        if (i < 0) return fail(error, QStringLiteral("size: an ISO metric thread, such as M6"));
        p.diameter = metricSizes()[size_t(i)].d / 1000, p.pitch = metricSizes()[size_t(i)].pitch / 1000;
    }
    p.diameter = j["diameter"].toDouble(p.diameter), p.pitch = j["pitch"].toDouble(p.pitch), p.grip = j["grip"].toDouble(p.grip), p.torque = j["torque"].toDouble(p.torque);
    p.frictionThread = j["frictionThread"].toDouble(p.frictionThread), p.frictionHead = j["frictionHead"].toDouble(p.frictionHead), p.strength = j["class"].toDouble(p.strength);
    p.bolt = material(j["bolt"].toObject()), p.clamped = material(j["clamped"].toObject());
    BoltedJoint b;
    std::string why;
    if (!boltedJoint(p, b, &why)) return fail(error, QString::fromStdString(why));
    result = {{"preload", b.preload}, {"boltStiffness", b.boltStiffness}, {"clampStiffness", b.clampStiffness}, {"loadShare", b.loadShare}, {"separation", b.separation},
              {"yieldLoad", b.yieldLoad}, {"utilisation", b.utilisation}};
    return true;
}

} // namespace forma
