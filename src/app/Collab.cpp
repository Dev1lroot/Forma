// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - the Collaborate menu, the command API in the window, and the Script Console.
//
// At start a running Forma listens on its local API socket (io/Session.h), so scripts and agents on this machine
// can work on the open model while you watch (tools/forma-api). Collaborate > Host Session opens the model to
// the LAN with a password; Join Session works on someone else's.
#include "MainWindow.h"
#include "core/HiddenLines.h"

#include "DockTitle.h"
#include "HistoryPanel.h"
#include "Viewport.h"
#include "io/Api.h"
#include "io/Session.h"

#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHostInfo>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QNetworkInterface>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QSplitter>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTimer>
#include <QVBoxLayout>

namespace forma {

namespace {

constexpr quint16 kDefaultPort = 47800;

QColor peerColor(int id) {
    static const QColor c[] = {QColor(230, 60, 60), QColor(40, 150, 230), QColor(240, 160, 20), QColor(150, 80, 220),
                               QColor(30, 170, 110), QColor(230, 80, 170)};
    return c[(id >= 0 ? id : -id) % 6];
}

QString defaultName() {
    QString n = qEnvironmentVariable("USER");
    if (n.isEmpty()) n = qEnvironmentVariable("USERNAME");
    return n.isEmpty() ? QStringLiteral("Me") : n;
}

QStringList lanAddresses() {
    QStringList out;
    for (const QHostAddress& a : QNetworkInterface::allAddresses())
        if (a.protocol() == QAbstractSocket::IPv4Protocol && !a.isLoopback()) out << a.toString();
    return out;
}

QJsonArray vec(const Vec3& v) { return {v.x, v.y, v.z}; }
bool vec(const QJsonValue& j, Vec3& out) {
    const QJsonArray a = j.toArray();
    if (a.size() != 3) return false;
    out = Vec3(a[0].toDouble(), a[1].toDouble(), a[2].toDouble());
    return true;
}

} // namespace

void MainWindow::buildCollab() {
    api_ = std::make_unique<Api>(doc_);
    addViewMethods();
    session_ = new Session(doc_, *api_);   // (deleted in ~MainWindow, before the document's hooks go)
    doc_.author = QSettings().value("collab/name", defaultName()).toString().toStdString();   // (whose steps these are)

    // History: every step with who made it (in a session, the shared model's, kept by the host)
    history_ = new HistoryPanel(*session_, undoAct_, redoAct_, this);
    historyDock_ = new QDockWidget(QStringLiteral("History"), this);
    historyDock_->setObjectName("HistoryPanel");
    historyDock_->setWidget(history_);
    giveDockTitleBar(historyDock_);
    historyDock_->setMinimumWidth(230);
    addDockWidget(Qt::LeftDockWidgetArea, historyDock_);
    if (hierarchyDock_) splitDockWidget(hierarchyDock_, historyDock_, Qt::Vertical);
    connect(session_, &Session::historyChanged, this, [this] { updateUndoActions(); });

    connect(session_, &Session::message, this, [this](const QString& m) {
        qInfo("%s", qPrintable(m));
        say(m, 6000);
    });
    connect(session_, &Session::chat, this, [this](const QString& from, const QString& text) {
        qInfo("chat %s: %s", qPrintable(from), qPrintable(text));
        say(QStringLiteral("%1: %2").arg(from, text), 12000);
    });
    connect(session_, &Session::modeChanged, this, [this] { updateCollabUi(); updateUndoActions(); });
    connect(session_, &Session::peersChanged, this, [this] { updateCollabUi(); });
    connect(session_, &Session::presenceChanged, this, [this](int) { updateCollabUi(); });
    connect(session_, &Session::stateReplaced, this, [this] { updateUndoActions(); });

    collabLabel_ = new QLabel(this);
    statusBar()->addPermanentWidget(collabLabel_);

    // Where we look from goes to the others, a few times a second at most, and only when it moved.
    presenceTimer_ = new QTimer(this);
    presenceTimer_->setInterval(150);
    connect(presenceTimer_, &QTimer::timeout, this, [this] {
        if (session_->mode() != Session::Hosting && session_->mode() != Session::Joined) return;
        const Camera& c = viewport_->camera();
        const QJsonObject p{{"eye", vec(c.eye)}, {"target", vec(c.target)}};
        if (p == lastPresence_) return;
        lastPresence_ = p;
        session_->sendPresence(p);
    });
    presenceTimer_->start();

    // The local API: on unless switched off (Collaborate > Local API), and never in the scripted runs.
    QSettings s;
    if (s.value("api/local", true).toBool() && !QStandardPaths::isTestModeEnabled()) {
        QString err;
        if (session_->startLocalApi(&err)) qInfo("API: listening on %s", qPrintable(session_->localApiPath()));
        else qWarning("API: cannot listen: %s", qPrintable(err));
    }

    QMenu* m = collabMenu_;
    m->addAction(QStringLiteral("&Host Session..."), this, [this] { hostSession(); });
    m->addAction(QStringLiteral("&Join Session..."), this, [this] { joinSession(); });
    QAction* leave = m->addAction(QStringLiteral("&Leave Session"), this, [this] { session_->leave(); });
    leave->setObjectName("collab_leave");
    QAction* chat = m->addAction(QStringLiteral("Send &Message..."), this, [this] {
        bool ok = false;
        const QString t = QInputDialog::getText(this, QStringLiteral("Message"), QStringLiteral("To everyone in the session:"),
                                                QLineEdit::Normal, {}, &ok);
        if (ok && !t.trimmed().isEmpty()) session_->sendChat(t.trimmed());
    });
    chat->setObjectName("collab_chat");
    QMenu* people = m->addMenu(QStringLiteral("&People"));
    people->setObjectName("collab_people");
    m->addSeparator();
    QAction* local = m->addAction(QStringLiteral("&Local API"));
    local->setCheckable(true);
    local->setObjectName("collab_local");
    local->setToolTip(QStringLiteral("Scripts and agents on this computer can work on the open model (tools/forma-api)"));
    connect(local, &QAction::toggled, this, [this](bool on) {
        QSettings().setValue("api/local", on);
        if (on == session_->localApiRunning()) return;
        if (!on) session_->stopLocalApi();
        else {
            QString err;
            if (!session_->startLocalApi(&err)) QMessageBox::warning(this, QStringLiteral("Local API"), err);
        }
        updateCollabUi();
    });
    m->addAction(QStringLiteral("&Copy API Socket Path"), this, [this] {
        QApplication::clipboard()->setText(session_->localApiPath());
        say(QStringLiteral("Copied: %1").arg(session_->localApiPath()), 4000);
    });
    m->addAction(QStringLiteral("&Script Console"), QKeySequence(QStringLiteral("Ctrl+Alt+J")), this, [this] { showScriptConsole(); });
    connect(m, &QMenu::aboutToShow, this, [this] { updateCollabUi(); });
    updateCollabUi();
}

void MainWindow::updateCollabUi() {
    if (!session_) return;
    const auto mode = session_->mode();
    const auto peers = session_->peers();
    QString label;
    if (mode == Session::Hosting)
        label = QStringLiteral("Hosting :%1, %2 joined").arg(session_->port()).arg(peers.size());
    else if (mode == Session::Joining)
        label = QStringLiteral("Joining...");
    else if (mode == Session::Joined)
        label = QStringLiteral("In a session with %1").arg(peers.size());
    collabLabel_->setText(label);
    collabLabel_->setVisible(!label.isEmpty());
    if (auto* a = collabMenu_->findChild<QAction*>("collab_leave")) {
        a->setEnabled(mode != Session::Off);
        a->setText(mode == Session::Hosting ? QStringLiteral("&Stop Hosting") : QStringLiteral("&Leave Session"));
    }
    if (auto* a = collabMenu_->findChild<QAction*>("collab_chat")) a->setEnabled(mode == Session::Hosting || mode == Session::Joined);
    if (auto* a = collabMenu_->findChild<QAction*>("collab_local")) {
        QSignalBlocker b(a);
        a->setChecked(session_->localApiRunning());
    }
    if (auto* pm = collabMenu_->findChild<QMenu*>("collab_people")) {
        pm->clear();
        if (peers.empty()) pm->addAction(QStringLiteral("(nobody)"))->setEnabled(false);
        for (const auto& p : peers) {
            QAction* a = pm->addAction(QStringLiteral("%1 (%2)").arg(p.name, p.role));
            Vec3 eye, target;
            if (vec(p.presence["eye"], eye) && vec(p.presence["target"], target))   // look where they look
                connect(a, &QAction::triggered, this, [this, eye, target] {
                    viewport_->camera().eye = eye;
                    viewport_->camera().target = target;
                    viewport_->cameraChanged();
                });
            else a->setEnabled(false);
        }
    }
    std::vector<Viewport::PeerMark> marks;
    for (const auto& p : peers) {
        Viewport::PeerMark mk;
        if (!vec(p.presence["eye"], mk.eye) || !vec(p.presence["target"], mk.target)) continue;
        mk.name = p.name;
        mk.color = peerColor(p.id);
        marks.push_back(mk);
    }
    for (Viewport* v : views_) v->setPeers(marks);
}

void MainWindow::hostSession() {
    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Host Session"));
    auto* form = new QFormLayout(&dlg);
    QSettings s;
    auto* name = new QLineEdit(s.value("collab/name", defaultName()).toString());
    auto* port = new QSpinBox;
    port->setRange(1024, 65535);
    port->setValue(s.value("collab/port", kDefaultPort).toInt());
    auto* pass = new QLineEdit;
    pass->setEchoMode(QLineEdit::Password);
    form->addRow(QStringLiteral("Your name:"), name);
    form->addRow(QStringLiteral("Port:"), port);
    form->addRow(QStringLiteral("Password:"), pass);
    auto* note = new QLabel(QStringLiteral("Others join with this computer's address: %1\n"
                                           "The connection is not encrypted: use it on a network you trust.")
                                .arg(lanAddresses().join(QStringLiteral(", "))));
    note->setWordWrap(true);
    note->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->addRow(note);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    bb->button(QDialogButtonBox::Ok)->setText(QStringLiteral("Host"));
    form->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted) return;
    if (pass->text().isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Host Session"), QStringLiteral("Choose a password: anyone on the network could join otherwise."));
        return;
    }
    s.setValue("collab/name", name->text());
    s.setValue("collab/port", port->value());
    QString err;
    if (!session_->host((quint16)port->value(), pass->text(), name->text(), &err))
        QMessageBox::warning(this, QStringLiteral("Host Session"), QStringLiteral("Cannot host on port %1: %2").arg(port->value()).arg(err));
}

void MainWindow::joinSession() {
    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Join Session"));
    auto* form = new QFormLayout(&dlg);
    QSettings s;
    auto* name = new QLineEdit(s.value("collab/name", defaultName()).toString());
    auto* addr = new QLineEdit(s.value("collab/address").toString());
    addr->setPlaceholderText(QStringLiteral("192.168.1.20"));
    auto* port = new QSpinBox;
    port->setRange(1, 65535);
    port->setValue(s.value("collab/joinPort", kDefaultPort).toInt());
    auto* pass = new QLineEdit;
    pass->setEchoMode(QLineEdit::Password);
    form->addRow(QStringLiteral("Your name:"), name);
    form->addRow(QStringLiteral("Host address:"), addr);
    form->addRow(QStringLiteral("Port:"), port);
    form->addRow(QStringLiteral("Password:"), pass);
    auto* note = new QLabel(QStringLiteral("Your open model is replaced by the shared one (save it first if you want to keep it)."));
    note->setWordWrap(true);
    form->addRow(note);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    bb->button(QDialogButtonBox::Ok)->setText(QStringLiteral("Join"));
    form->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted || addr->text().trimmed().isEmpty()) return;
    if (!maybeSave()) return;
    s.setValue("collab/name", name->text());
    s.setValue("collab/address", addr->text().trimmed());
    s.setValue("collab/joinPort", port->value());
    session_->join(addr->text().trimmed(), (quint16)port->value(), pass->text(), name->text());
}

// ---- methods that need the window ---------------------------------------------------------------------------------

void MainWindow::addViewMethods() {
    Api& api = *api_;
    api.add("view.screenshot",
            {"{path?, width?, height?}",
             "The 3D view as a PNG: written to path, or answered as base64 in \"png\" (remote callers: always base64).", false,
             [this, &api](const QJsonObject& p, QString* err) -> QJsonValue {
                 QImage img = viewport_->grabFramebuffer();
                 if (img.isNull()) return *err = "the view could not be read", QJsonValue();
                 const int w = p["width"].toInt(0), h = p["height"].toInt(0);
                 // (one side given: exactly that, the other in proportion)
                 if (w > 0 && h > 0) img = img.scaled(w, h, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                 else if (w > 0) img = img.scaledToWidth(w, Qt::SmoothTransformation);
                 else if (h > 0) img = img.scaledToHeight(h, Qt::SmoothTransformation);
                 const QString path = p["path"].toString();
                 if (!path.isEmpty() && !api.remote()) {
                     if (!img.save(path)) return *err = "cannot write " + path, QJsonValue();
                     return QJsonObject{{"path", path}, {"width", img.width()}, {"height", img.height()}};
                 }
                 QByteArray png;
                 QBuffer buf(&png);
                 buf.open(QIODevice::WriteOnly);
                 img.save(&buf, "PNG");
                 return QJsonObject{{"png", QString::fromLatin1(png.toBase64())}, {"width", img.width()}, {"height", img.height()}};
             }});
    api.add("view.camera",
            {"{eye?, target?, up?, fov?, perspective?}", "Sets what is given, answers the camera.", false,
             [this](const QJsonObject& p, QString* err) -> QJsonValue {
                 Camera& c = viewport_->camera();
                 Vec3 v;
                 if (p.contains("eye") && !vec(p["eye"], v)) return *err = "eye: [x,y,z]", QJsonValue();
                 if (p.contains("eye")) c.eye = v;
                 if (p.contains("target") && !vec(p["target"], v)) return *err = "target: [x,y,z]", QJsonValue();
                 if (p.contains("target")) c.target = v;
                 if (p.contains("up") && vec(p["up"], v)) c.up = v;
                 if (p.contains("fov")) c.fovY = std::clamp(p["fov"].toDouble(), 1.0, 170.0);
                 if (p.contains("perspective")) viewport_->setPerspective(p["perspective"].toBool());
                 if ((c.eye - c.target).length() < 1e-9) return *err = "eye and target: not the same point", QJsonValue();
                 viewport_->cameraChanged();
                 viewport_->update();
                 return QJsonObject{{"eye", vec(c.eye)}, {"target", vec(c.target)}, {"up", vec(c.up)}, {"fov", c.fovY},
                                    {"perspective", c.perspective}};
             }});
    api.add("view.zoomExtents", {"{}", "Frames the whole model.", false, [this](const QJsonObject&, QString*) -> QJsonValue {
                viewport_->zoomExtents();
                return true;
            }});
    api.add("view.standard", {"{view: top|bottom|front|back|left|right|iso}", "A standard view (as the Camera menu's: front looks along +Y).", false,
                              [this](const QJsonObject& p, QString* err) -> QJsonValue {
                                  Vec3 dir, up;
                                  if (!namedView(p["view"].toString().toStdString(), dir, up))
                                      return *err = "view: top, bottom, front, back, left, right or iso", QJsonValue();
                                  viewport_->setStandardView(dir);
                                  return true;
                              }});
    api.add("view.orbit",
            {"{degrees, axis?: z|x|y|[x,y,z] = z, around?: target|selection|model|[x,y,z] = target}",
             "Turns the camera around an axis through a point (the view's target, the selection's or the model's centre): "
             "the model seems to turn the other way. Answers the camera.",
             false, [this](const QJsonObject& p, QString* err) -> QJsonValue {
                 Camera& c = viewport_->camera();
                 Vec3 axis(0, 0, 1);
                 const QJsonValue a = p["axis"];
                 if (a.isString()) {
                     const QString n = a.toString().toLower();
                     if (n == "x") axis = Vec3(1, 0, 0);
                     else if (n == "y") axis = Vec3(0, 1, 0);
                     else if (n != "z") return *err = "axis: x, y, z or [x,y,z]", QJsonValue();
                 } else if (!a.isUndefined() && !vec(a, axis)) return *err = "axis: x, y, z or [x,y,z]", QJsonValue();
                 if (axis.length() < 1e-9) return *err = "axis: not zero", QJsonValue();
                 axis = axis.normalized();
                 Vec3 pivot = c.target;
                 const QJsonValue ar = p["around"];
                 if (ar.isString() && ar.toString() != "target") {
                     const QString n = ar.toString();
                     if (n != "selection" && n != "model") return *err = "around: target, selection, model or [x,y,z]", QJsonValue();
                     Vec3 mn(1e300, 1e300, 1e300), mx(-1e300, -1e300, -1e300);
                     for (const ProjectionPart& part : projectionParts(doc_, n == "model")) {
                         const Mesh& m = *part.mesh;
                         auto grow = [&](Id v) {
                             const Vec3 w = part.xf.transformPoint(m.pos(v));
                             mn = Vec3(std::min(mn.x, w.x), std::min(mn.y, w.y), std::min(mn.z, w.z));
                             mx = Vec3(std::max(mx.x, w.x), std::max(mx.y, w.y), std::max(mx.z, w.z));
                         };
                         if (part.all) {
                             for (Id v = 0; v < (Id)m.vertices.size(); ++v)
                                 if (m.vertices[v].alive) grow(v);
                         } else {
                             for (Id f : part.faces)
                                 for (Id v : m.faceVertices(f)) grow(v);
                             for (Id e : part.edges) grow(m.edges[e].v[0]), grow(m.edges[e].v[1]);
                         }
                     }
                     if (mn.x > mx.x) return *err = n == "model" ? "the model is empty" : "nothing selected", QJsonValue();
                     pivot = (mn + mx) * 0.5;
                 } else if (!ar.isUndefined() && !ar.isString() && !vec(ar, pivot)) return *err = "around: target, selection, model or [x,y,z]", QJsonValue();
                 const double t = p["degrees"].toDouble() * kPi / 180;
                 auto turn = [&](const Vec3& v) { // Rodrigues
                     return v * std::cos(t) + axis.cross(v) * std::sin(t) + axis * (axis.dot(v) * (1 - std::cos(t)));
                 };
                 c.eye = pivot + turn(c.eye - pivot);
                 c.target = pivot + turn(c.target - pivot);
                 c.up = turn(c.up);
                 viewport_->cameraChanged();
                 viewport_->update();
                 return QJsonObject{{"eye", vec(c.eye)}, {"target", vec(c.target)}, {"up", vec(c.up)}, {"fov", c.fovY},
                                    {"perspective", c.perspective}};
             }});
    api.add("render.frame",
            {"{camera?: id|name | eye?, target?, up?, fov?, perspective?, only?: [instance], hide?: [instance], edges?, path?, width?, height?}",
             "The 3D view as an image (Render > Capture View), what a camera placed in the model sees, or a look from eye at target "
             "(what is not given is the view's; the view itself stays where it is). only / hide: these instances alone / left out, in the "
             "picture only. Written to path (.png .jpg .webp), or answered as base64 PNG in \"png\" (remote callers: always base64).",
             false, [this, &api](const QJsonObject& p, QString* err) -> QJsonValue {
                 Id cam = kNone;
                 if (p.contains("camera")) {
                     const auto& objs = doc_.state.objects;
                     const QJsonValue c = p["camera"];
                     for (Id i = 0; i < (Id)objs.size() && cam == kNone; ++i)
                         if (objs[i].alive && objs[i].isCamera() &&
                             (c.isDouble() ? c.toInt() == i : QString::fromStdString(objs[i].name) == c.toString()))
                             cam = i;
                     if (cam == kNone) return *err = "camera: the id or name of a camera in the model", QJsonValue();
                 }
                 // The picture's own camera, instances and edges: put back as they were however this ends.
                 struct Back {
                     MainWindow& w;
                     Camera camera;
                     RenderStyle style;
                     Selection selection;
                     std::vector<std::pair<Id, bool>> hidden;
                     bool touched = false;
                     ~Back() {
                         if (!touched) return;
                         w.viewport_->camera() = camera;
                         w.doc_.style = style;
                         w.doc_.selection = selection;
                         for (const auto& [i, h] : hidden) w.doc_.state.instances[i].hidden = h;
                         w.viewport_->update();
                     }
                 } back{*this, viewport_->camera(), doc_.style, doc_.selection, {}};
                 Camera look = viewport_->camera();
                 for (const auto& [key, to] : {std::pair<const char*, Vec3*>{"eye", &look.eye}, {"target", &look.target}, {"up", &look.up}})
                     if (p.contains(QLatin1String(key)) && !vec(p[QLatin1String(key)], *to)) return *err = QStringLiteral("%1: [x,y,z]").arg(QLatin1String(key)), QJsonValue();
                 if (p.contains("fov")) look.fovY = std::clamp(p["fov"].toDouble(), 1.0, 170.0);
                 if (p.contains("perspective")) look.perspective = p["perspective"].toBool();
                 if ((look.eye - look.target).length() < 1e-9) return *err = "eye and target: not the same point", QJsonValue();
                 const bool own = p.contains("eye") || p.contains("target") || p.contains("up") || p.contains("fov") || p.contains("perspective");
                 if (own && cam != kNone) return *err = "camera, or eye and target: not both", QJsonValue();
                 std::set<Id> only, hide;
                 for (const auto& [key, to] : {std::pair<const char*, std::set<Id>*>{"only", &only}, {"hide", &hide}})
                     for (const QJsonValue& v : p[QLatin1String(key)].toArray()) {
                         const Id i = v.toInt(-1);
                         if (i < 0 || i >= (Id)doc_.state.instances.size() || !doc_.state.instances[i].alive) return *err = "no such instance", QJsonValue();
                         to->insert(i);
                     }
                 if (own || !only.empty() || !hide.empty() || p.contains("edges")) {
                     back.touched = true;
                     if (own) viewport_->camera() = look;
                     if (p.contains("edges")) doc_.style.edges = p["edges"].toBool();
                     doc_.selection.clear();
                     // (what is asked for shows with all it is inside of and all inside it)
                     auto within = [&](Id i, const std::set<Id>& s) {
                         for (; i != kNone; i = doc_.state.instances[i].parent)
                             if (s.count(i)) return true;
                         return false;
                     };
                     std::set<Id> above;
                     for (Id i : only)
                         for (Id k = i; k != kNone; k = doc_.state.instances[k].parent) above.insert(k);
                     for (Id i = 0; i < (Id)doc_.state.instances.size(); ++i) {
                         auto& I = doc_.state.instances[i];
                         if (!I.alive) continue;
                         const bool h = hide.count(i) || (!only.empty() && !above.count(i) && !within(i, only)) ? true : only.empty() ? I.hidden : false;
                         if (h == I.hidden) continue;
                         back.hidden.push_back({i, I.hidden});
                         I.hidden = h;
                     }
                 }
                 QImage img;
                 if (!captureView(cam, {}, &img)) return *err = "the view could not be read", QJsonValue();
                 const int w = p["width"].toInt(0), h = p["height"].toInt(0);
                 // (one side given: exactly that, the other in proportion)
                 if (w > 0 && h > 0) img = img.scaled(w, h, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                 else if (w > 0) img = img.scaledToWidth(w, Qt::SmoothTransformation);
                 else if (h > 0) img = img.scaledToHeight(h, Qt::SmoothTransformation);
                 const QString path = p["path"].toString();
                 if (!path.isEmpty() && !api.remote()) {
                     if (!img.save(path)) return *err = "cannot write " + path, QJsonValue();
                     return QJsonObject{{"path", path}, {"width", img.width()}, {"height", img.height()}};
                 }
                 QByteArray png;
                 QBuffer buf(&png);
                 buf.open(QIODevice::WriteOnly);
                 img.save(&buf, "PNG");
                 return QJsonObject{{"png", QString::fromLatin1(png.toBase64())}, {"width", img.width()}, {"height", img.height()}};
             }});
    api.add("view.style", {"{faceStyle?: wireframe|hiddenline|shaded|textures|monochrome, colors?, textures?, shaders?, xray?, edges?, backEdges?, shadows?}",
                           "The display style.", false, [this](const QJsonObject& p, QString* err) -> QJsonValue {
                               RenderStyle& st = doc_.style;
                               if (p.contains("faceStyle")) {
                                   static const std::map<QString, RenderStyle::FaceStyle> fs{
                                       {"wireframe", RenderStyle::Wireframe}, {"hiddenline", RenderStyle::HiddenLine},
                                       {"shaded", RenderStyle::Shaded},       {"textures", RenderStyle::ShadedTextures},
                                       {"monochrome", RenderStyle::Monochrome}};
                                   auto it = fs.find(p["faceStyle"].toString().toLower());
                                   if (it == fs.end()) return *err = "faceStyle: wireframe, hiddenline, shaded, textures or monochrome", QJsonValue();
                                   st.faceStyle = it->second;
                                   if (st.faceStyle == RenderStyle::Shaded) st.textures = false; // (as it always meant)
                                   st.normalizeFaceStyle();
                               }
                               if (p.contains("colors")) st.colors = p["colors"].toBool();
                               if (p.contains("textures")) st.textures = p["textures"].toBool();
                               if (p.contains("shaders")) st.shaders = p["shaders"].toBool();
                               if (p.contains("xray")) st.xray = p["xray"].toBool();
                               if (p.contains("edges")) st.edges = p["edges"].toBool();
                               if (p.contains("backEdges")) st.backEdges = p["backEdges"].toBool();
                               if (p.contains("shadows")) st.shadows = p["shadows"].toBool();
                               syncStyleActions();
                               for (Viewport* v : views_) v->update();
                               return true;
                           }});
    api.add("session.info", {"{}", "The LAN session: mode, port, revision, people.", false, [this](const QJsonObject&, QString*) -> QJsonValue {
                static const char* modes[] = {"off", "hosting", "joining", "joined"};
                QJsonArray people;
                for (const auto& p : session_->peers())
                    people.append(QJsonObject{{"id", p.id}, {"name", p.name}, {"role", p.role}, {"presence", p.presence}});
                return QJsonObject{{"mode", modes[session_->mode()]}, {"port", session_->port()},
                                   {"revision", (qint64)session_->revision()}, {"people", people},
                                   {"localApi", session_->localApiPath()}};
            }});
    // (local callers only, like the methods that touch files: a peer cannot start or end the host's session)
    Api::Method host{"{port?=47800, password, name?}", "Hosts a LAN session (as Collaborate > Host Session).", false,
                     [this](const QJsonObject& p, QString* err) -> QJsonValue {
                         if (!session_->host((quint16)p["port"].toInt(kDefaultPort), p["password"].toString(), p["name"].toString(defaultName()), err))
                             return QJsonValue();
                         return QJsonObject{{"port", session_->port()}, {"addresses", QJsonArray::fromStringList(lanAddresses())}};
                     }};
    host.files = true;
    api.add("session.host", host);
    Api::Method join{"{address, port?=47800, password, name?}", "Joins a LAN session (answers at once; session.info tells when joined).", false,
                     [this](const QJsonObject& p, QString* err) -> QJsonValue {
                         if (p["address"].toString().isEmpty()) return *err = "address", QJsonValue();
                         session_->join(p["address"].toString(), (quint16)p["port"].toInt(kDefaultPort), p["password"].toString(),
                                        p["name"].toString(defaultName()));
                         return true;
                     }};
    join.files = true;
    api.add("session.join", join);
    Api::Method leave{"{}", "Stops hosting, or leaves the session.", false, [this](const QJsonObject&, QString*) -> QJsonValue {
                          session_->leave();
                          return true;
                      }};
    leave.files = true;
    api.add("session.leave", leave);
    api.add("session.chat", {"{text}", "Says something to everyone in the session (shown in their status bar).", false,
                             [this](const QJsonObject& p, QString*) -> QJsonValue {
                                 session_->sendChat(p["text"].toString());
                                 return true;
                             }});
}

// ---- Script Console ------------------------------------------------------------------------------------------------

void MainWindow::showScriptConsole() {
    if (!scriptDock_) {
        scriptDock_ = new QDockWidget(QStringLiteral("Script Console"), this);
        scriptDock_->setObjectName("scriptConsole");
        auto* w = new QWidget;
        auto* lay = new QVBoxLayout(w);
        lay->setContentsMargins(4, 4, 4, 4);
        auto* split = new QSplitter(Qt::Vertical);
        auto* code = new QPlainTextEdit;
        code->setPlaceholderText(QStringLiteral(
            "// JavaScript. forma.<group>.<method>({...}); log(...) prints below. Everything a run changes is one Undo.\n"
            "var f = forma.mesh.polygon({points: [[0,0,0],[2,0,0],[2,1,0],[0,1,0]]}).faces[0];\n"
            "forma.mesh.pushPull({face: f, distance: 1});\n"
            "log(forma.doc.info());"));
        QFont mono(QStringLiteral("monospace"));
        mono.setStyleHint(QFont::Monospace);
        code->setFont(mono);
        code->setPlainText(QSettings().value("scriptConsole/code").toString());
        auto* out = new QPlainTextEdit;
        out->setReadOnly(true);
        out->setFont(mono);
        split->addWidget(code);
        split->addWidget(out);
        split->setStretchFactor(0, 3);
        split->setStretchFactor(1, 1);
        lay->addWidget(split);
        auto* row = new QHBoxLayout;
        auto* run = new QPushButton(QStringLiteral("Run (Ctrl+Enter)"));
        auto* help = new QPushButton(QStringLiteral("Methods"));
        row->addWidget(run);
        row->addWidget(help);
        row->addStretch();
        lay->addLayout(row);
        scriptDock_->setWidget(w);
        addDockWidget(Qt::BottomDockWidgetArea, scriptDock_);
        auto doRun = [this, code, out] {
            QSettings().setValue("scriptConsole/code", code->toPlainText());
            QString err;
            viewport_->cancelTool();
            const QJsonObject r = api_->call("script.eval", {{"code", code->toPlainText()}}, &err).toObject();
            for (const auto& l : r["log"].toArray()) out->appendPlainText(l.toString());
            if (!err.isEmpty()) out->appendPlainText(QStringLiteral("Error: %1").arg(err));
            else if (!r["value"].isNull())
                out->appendPlainText(QStringLiteral("=> %1").arg(r["value"].isObject() || r["value"].isArray()
                                                                     ? QString::fromUtf8(QJsonDocument::fromVariant(r["value"].toVariant()).toJson(QJsonDocument::Compact))
                                                                     : r["value"].toVariant().toString()));
        };
        connect(run, &QPushButton::clicked, this, doRun);
        auto* sc = new QAction(code);
        sc->setShortcut(QKeySequence(QStringLiteral("Ctrl+Return")));
        sc->setShortcutContext(Qt::WidgetShortcut);
        code->addAction(sc);
        connect(sc, &QAction::triggered, this, doRun);
        connect(help, &QPushButton::clicked, this, [this, out] {
            for (const auto& [n, m] : api_->methods()) out->appendPlainText(QStringLiteral("%1 %2  %3").arg(n, m.params, m.doc));
        });
    }
    scriptDock_->show();
    scriptDock_->raise();
}

} // namespace forma
