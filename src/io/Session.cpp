// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - sessions (see Session.h).
#include "Session.h"

#include "core/Components.h"
#include "io/NativeFormat.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMessageAuthenticationCode>
#include <QRandomGenerator>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

#include <algorithm>
#include <optional>

namespace forma {

namespace {
constexpr qint64 kMaxLine = 512ll << 20;   // a line (a whole model, base64) longer than this ends the connection
constexpr int kProtocol = 1;
}

struct Session::Conn {
    QIODevice* dev = nullptr;
    bool tcp = false;
    bool authed = false;
    bool subscribed = false;
    int peer = 0;
    QString name, role;
    QByteArray nonce, buf;
    QJsonObject presence;
    int ops = 0;   // op.begin without its op.commit or op.cancel yet
};

Session::Session(Document& doc, Api& api, QObject* parent) : QObject(parent), doc_(doc), api_(api) {
    prevHistory_ = doc_.onHistory;
    doc_.onHistory = [this](const std::string& what) { afterHistory(what); };
    flush_ = new QTimer(this);
    flush_->setSingleShot(true);
    flush_->setInterval(0);
    connect(flush_, &QTimer::timeout, this, &Session::flushNow);
    retry_ = new QTimer(this);
    retry_->setInterval(100);
    connect(retry_, &QTimer::timeout, this, &Session::tryPending);
}

Session::~Session() {
    leave();
    stopLocalApi();
    doc_.onHistory = prevHistory_;
}

QByteArray Session::authCode(const QString& password, const QByteArray& nonce) {
    return QMessageAuthenticationCode::hash(nonce, password.toUtf8(), QCryptographicHash::Sha256).toHex();
}

// ---- local API ---------------------------------------------------------------------------------------------------

bool Session::startLocalApi(QString* error, const QString& pathIn) {
    if (local_) return true;
    QString path = pathIn;
    if (path.isEmpty()) {
        QString dir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
        if (dir.isEmpty()) dir = QDir::tempPath();
        path = QDir(dir).filePath("forma-api.sock");
        QLocalSocket probe;
        probe.connectToServer(path);
        if (probe.waitForConnected(200)) {   // another Forma answers there
            probe.disconnectFromServer();
            path = QDir(dir).filePath(QStringLiteral("forma-api-%1.sock").arg(QCoreApplication::applicationPid()));
        }
    }
    QLocalServer::removeServer(path);   // (a socket file left by a Forma that crashed)
    auto srv = std::make_unique<QLocalServer>();
    srv->setSocketOptions(QLocalServer::UserAccessOption);
    if (!srv->listen(path)) {
        if (error) *error = srv->errorString();
        return false;
    }
    connect(srv.get(), &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket* s = local_->nextPendingConnection()) attach(s, false);
    });
    local_ = std::move(srv);
    localPath_ = path;
    return true;
}

void Session::stopLocalApi() {
    if (!local_) return;
    std::vector<Conn*> drops;
    for (auto& [dev, c] : conns_)
        if (!c->tcp) drops.push_back(c.get());
    for (Conn* c : drops) drop(c);
    local_->close();
    local_.reset();
    localPath_.clear();
}

bool Session::localApiRunning() const { return local_ && local_->isListening(); }

// ---- connections -------------------------------------------------------------------------------------------------

void Session::attach(QIODevice* dev, bool tcp) {
    auto c = std::make_unique<Conn>();
    c->dev = dev;
    c->tcp = tcp;
    c->authed = !tcp;   // (the local socket: only this user can open it)
    Conn* cp = c.get();
    conns_[dev] = std::move(c);
    connect(dev, &QIODevice::readyRead, this, [this, dev] {
        auto it = conns_.find(dev);
        if (it == conns_.end()) return;
        Conn& c = *it->second;
        c.buf += dev->readAll();
        qsizetype nl;
        while ((nl = c.buf.indexOf('\n')) >= 0) {
            const QByteArray line = c.buf.left(nl);
            c.buf.remove(0, nl + 1);
            onLine(c, line);
            if (!conns_.count(dev)) return;   // (dropped while handling it)
        }
        if (c.buf.size() > kMaxLine) drop(&c);
    });
    auto gone = [this, dev] {
        auto it = conns_.find(dev);
        if (it != conns_.end()) drop(it->second.get());
    };
    if (auto* s = qobject_cast<QTcpSocket*>(dev)) connect(s, &QTcpSocket::disconnected, this, gone);
    if (auto* s = qobject_cast<QLocalSocket*>(dev)) connect(s, &QLocalSocket::disconnected, this, gone);
    if (tcp && dev != upstream_) {   // a peer joining our session: say hello, ask for the password
        cp->nonce.resize(24);
        QRandomGenerator::system()->fillRange(reinterpret_cast<quint32*>(cp->nonce.data()), 6);
        send(dev, {{"hello", "forma"}, {"protocol", kProtocol}, {"nonce", QString::fromLatin1(cp->nonce.toBase64())}, {"session", myName_}});
    }
}

void Session::drop(Conn* c) {
    QIODevice* dev = c->dev;
    const bool wasPeer = c->tcp && c->authed && dev != upstream_;
    const QString name = c->name;
    auto it = conns_.find(dev);
    if (it == conns_.end()) return;
    auto keep = std::move(it->second);
    conns_.erase(it);
    dev->disconnect(this);
    if (auto* s = qobject_cast<QTcpSocket*>(dev)) s->abort();
    if (auto* s = qobject_cast<QLocalSocket*>(dev)) s->abort();
    dev->deleteLater();
    if (keep->ops > 0) {   // (a script that died in the middle of a step: left open, nothing could be undone any more)
        api_.cancelOps(keep->ops);
        emit message(QStringLiteral("%1 left in the middle of a step: it was undone").arg(name.isEmpty() ? QStringLiteral("An API client") : name));
    }
    if (dev == upstream_) {   // lost the host
        upstream_ = nullptr;
        remotePeers_.clear();
        sharedHistory_.clear();
        sharedIndex_ = 0;
        const bool was = mode_ != Off;
        mode_ = Off;
        pendingCommits_ = 0;
        if (was) {
            emit message(QStringLiteral("Left the session"));
            emit modeChanged();
            emit peersChanged();
        }
        return;
    }
    if (wasPeer) {
        emit message(QStringLiteral("%1 left the session").arg(name));
        const QJsonObject ev{{"event", "peers"}, {"peers", peerList(0)}};
        for (auto& [d, o] : conns_)
            if (o->tcp && o->authed) send(d, ev);
        emit peersChanged();
    }
}

void Session::send(QIODevice* dev, const QJsonObject& o) {
    if (!dev || !dev->isOpen()) return;
    QByteArray b = QJsonDocument(o).toJson(QJsonDocument::Compact);
    b.append('\n');
    dev->write(b);
}

void Session::onLine(Conn& c, const QByteArray& line) {
    if (line.trimmed().isEmpty()) return;
    QJsonParseError pe;
    const QJsonDocument jd = QJsonDocument::fromJson(line, &pe);
    if (!jd.isObject()) {
        send(c.dev, {{"error", "not a JSON object: " + pe.errorString()}});
        return;
    }
    if (c.dev == upstream_) guestLine(jd.object());
    else hostLine(c, jd.object());
}

// ---- hosting -----------------------------------------------------------------------------------------------------

bool Session::host(quint16 port, const QString& password, const QString& name, QString* error) {
    if (mode_ != Off) leave();
    if (password.isEmpty()) {
        if (error) *error = QStringLiteral("a session needs a password");
        return false;
    }
    auto srv = std::make_unique<QTcpServer>();
    if (!srv->listen(QHostAddress::Any, port)) {
        if (error) *error = srv->errorString();
        return false;
    }
    connect(srv.get(), &QTcpServer::newConnection, this, [this] {
        while (QTcpSocket* s = tcp_->nextPendingConnection()) {
            s->setParent(nullptr);
            attach(s, true);
        }
    });
    tcp_ = std::move(srv);
    password_ = password;
    myName_ = name.isEmpty() ? QStringLiteral("Host") : name;
    doc_.author = myName_.toStdString();
    mode_ = Hosting;
    emit message(QStringLiteral("Hosting a session on port %1").arg(tcp_->serverPort()));
    emit modeChanged();
    return true;
}

quint16 Session::port() const { return tcp_ ? tcp_->serverPort() : 0; }

QJsonArray Session::peerList(int except) const {
    QJsonArray a;
    if (mode_ == Hosting) a.append(QJsonObject{{"id", 0}, {"name", myName_}, {"role", "host"}});
    for (const auto& [d, c] : conns_)
        if (c->tcp && c->authed && c->peer != except && d != upstream_)
            a.append(QJsonObject{{"id", c->peer}, {"name", c->name}, {"role", c->role}});
    return a;
}

std::vector<Session::Peer> Session::peers() const {
    std::vector<Peer> out;
    if (mode_ == Hosting) {
        for (const auto& [d, c] : conns_)
            if (c->tcp && c->authed) out.push_back({c->peer, c->name, c->role, c->presence});
    } else {
        for (const auto& [id, p] : remotePeers_) out.push_back(p);
    }
    return out;
}

void Session::hostLine(Conn& c, const QJsonObject& o) {
    if (c.tcp && !c.authed) {
        const QByteArray want = authCode(password_, c.nonce), got = o["auth"].toString().toLatin1();
        // (constant time: how much of a guess was right must not show in how long the answer takes)
        bool ok = mode_ == Hosting && got.size() == want.size();
        unsigned diff = 0;
        for (qsizetype i = 0; ok && i < want.size(); ++i) diff |= unsigned(want[i] ^ got[i]);
        ok = ok && diff == 0;
        if (!ok) {
            send(c.dev, {{"error", "wrong password"}});
            QIODevice* dev = c.dev;
            QTimer::singleShot(1000, this, [this, dev] {   // (slows down guessing)
                auto it = conns_.find(dev);
                if (it != conns_.end()) drop(it->second.get());
            });
            c.nonce.clear();   // (no second try on this connection)
            return;
        }
        c.authed = true;
        c.peer = nextPeer_++;
        c.name = o["name"].toString().left(64);
        if (c.name.isEmpty()) c.name = QStringLiteral("Guest %1").arg(c.peer);
        c.role = o["role"].toString() == "api" ? "api" : "editor";
        send(c.dev, {{"welcome", true}, {"you", c.peer}, {"rev", (qint64)rev_}, {"peers", peerList(c.peer)}});
        if (c.role == "editor")
            send(c.dev, {{"event", "state"}, {"rev", (qint64)rev_}, {"by", 0}, {"what", "join"},
                         {"data", QString::fromLatin1(packState())}, {"history", historyJson()}});
        const QJsonObject ev{{"event", "peers"}, {"peers", peerList(0)}};
        for (auto& [d, other] : conns_)
            if (other.get() != &c && other->tcp && other->authed) send(d, ev);
        emit message(QStringLiteral("%1 joined the session (%2)").arg(c.name, c.role));
        emit peersChanged();
        return;
    }
    if (!c.tcp && o.contains("name") && !o.contains("method")) {   // (a local client says who it is)
        c.name = o["name"].toString().left(64);
        if (o.contains("id")) send(c.dev, {{"id", o["id"]}, {"result", true}});
        return;
    }
    if (o.contains("subscribe")) {
        c.subscribed = o["subscribe"].toBool(true);
        if (o.contains("id")) send(c.dev, {{"id", o["id"]}, {"result", true}});
        return;
    }
    if (o.contains("method")) {
        std::optional<Api::RemoteScope> scope;
        if (c.tcp) scope.emplace(api_);
        broadcastBy_ = c.tcp ? c.peer : 0;
        const std::string was = doc_.author;   // (the steps this request makes are theirs)
        doc_.author = (c.name.isEmpty() ? QStringLiteral("API") : c.name).toStdString();
        const int open = api_.openOps();
        const QJsonObject answer = api_.handle(o);
        c.ops = std::max(0, c.ops + api_.openOps() - open);
        doc_.author = was;
        send(c.dev, answer);
        if (!flush_->isActive()) broadcastBy_ = 0;   // (it changed nothing: what comes next is not theirs)
        return;
    }
    if (o.contains("commit") && c.tcp && c.role == "editor") {
        queuedCommits_.emplace_back(c.peer, o["commit"].toObject());
        tryPending();
        return;
    }
    if (o.contains("presence") && c.tcp) {
        c.presence = o["presence"].toObject();
        const QJsonObject ev{{"event", "presence"}, {"peer", c.peer}, {"name", c.name}, {"data", c.presence}};
        for (auto& [d, other] : conns_)
            if (other.get() != &c && other->tcp && other->authed && other->role == "editor") send(d, ev);
        emit presenceChanged(c.peer);
        return;
    }
    if (o.contains("chat") && c.tcp) {
        const QString text = o["chat"].toString().left(2000);
        const QJsonObject ev{{"event", "chat"}, {"from", c.name}, {"text", text}};
        for (auto& [d, other] : conns_)
            if (other.get() != &c && other->tcp && other->authed) send(d, ev);
        emit chat(c.name, text);
        return;
    }
    send(c.dev, {{"error", "expected a request {id, method, params}"}});
}

// The model as the session carries it: every component closed, as a .forma package, base64.
QByteArray Session::packState() const { return modelToPackage(closedState(doc_.state)).toBase64(); }

bool Session::unpackState(const QByteArray& b64, ModelState& out, QString* err) const {
    const QByteArray zip = QByteArray::fromBase64(b64);
    return modelFromPackage(zip, out, nullptr, err);
}

namespace {
// Puts a model from the session in place, keeping the component this side has open (when it is still there).
void replaceKeepingOpen(Document& doc, ModelState&& st) {
    std::vector<Id> chain = doc.state.outerOpen;
    if (doc.state.editing != kNone) chain.push_back(doc.state.editing);
    doc.state = std::move(st);
    doc.selection.clear();
    ++doc.materialsRevision;
    for (Id i : chain) {
        if (i < 0 || i >= (Id)doc.state.instances.size() || !doc.state.instances[i].alive ||
            doc.state.instances[i].parent != doc.state.activeDef())
            break;
        doc.openComponent(i);
    }
    doc.validateSelection();
}
} // namespace

void Session::tryPending() {
    if (doc_.inOp()) {   // (a tool is in the middle of an edit: after it)
        if (!retry_->isActive()) retry_->start();
        return;
    }
    retry_->stop();
    if (mode_ == Joined && !queuedState_.isEmpty()) {
        const QJsonObject o = queuedState_;
        queuedState_ = {};
        applyState(o);
    }
    if (mode_ != Hosting) {
        queuedCommits_.clear();
        return;
    }
    auto commits = std::move(queuedCommits_);
    queuedCommits_.clear();
    for (auto& [peer, cm] : commits) {
        // A change of ours (or the commit before) not yet sent out is a newer revision already: a commit made
        // without it is stale, however soon it came in.
        if (flush_->isActive()) flushNow();
        Conn* c = nullptr;
        for (auto& [d, o] : conns_)
            if (o->peer == peer && o->tcp && o->authed) c = o.get();
        if (!c) continue;
        const QString what = cm["what"].toString("Edit").left(120);
        if ((quint64)cm["base"].toInteger(-1) != rev_) {
            send(c->dev, {{"event", "rejected"}, {"what", what}, {"rev", (qint64)rev_}});
            send(c->dev, {{"event", "state"}, {"rev", (qint64)rev_}, {"by", 0}, {"what", "resync"},
                          {"data", QString::fromLatin1(packState())}, {"history", historyJson()}});
            continue;
        }
        ModelState st;
        QString err;
        if (!unpackState(cm["data"].toString().toLatin1(), st, &err)) {
            send(c->dev, {{"event", "rejected"}, {"what", what}, {"error", err}});
            continue;
        }
        broadcastBy_ = peer;
        const std::string was = doc_.author;
        doc_.author = c->name.toStdString();
        doc_.beginOp(what.toStdString());
        doc_.author = was;
        replaceKeepingOpen(doc_, std::move(st));
        doc_.commitOp();   // (-> afterHistory -> the new revision goes out, "by" this peer)
    }
}

void Session::afterHistory(const std::string& what) {
    if (prevHistory_) prevHistory_(what);
    if (applying_) return;
    QString w = QString::fromStdString(what);
    // "did X" / "undid X" / "redid X": the session shows X, and whether it was undone
    if (w.startsWith("did ")) w = w.mid(4);
    broadcastWhat_ = w;
    flush_->start();   // (after: undo calls this before it has swapped the model)
}

void Session::flushNow() {
    flush_->stop();
    if (mode_ == Joined) {
        sendOwnCommit(broadcastWhat_);
        notifySubscribers(broadcastWhat_);
    } else {
        broadcastState(broadcastWhat_, broadcastBy_);
    }
    broadcastBy_ = 0;
}

void Session::notifySubscribers(const QString& what) {
    for (auto& [d, c] : conns_)
        if (!c->tcp && c->subscribed) send(d, {{"event", "changed"}, {"rev", (qint64)rev_}, {"what", what}});
}

void Session::broadcastState(const QString& what, int by) {
    ++rev_;
    QByteArray data;
    for (auto& [d, c] : conns_) {
        if (d == upstream_) continue;
        if (c->tcp && c->authed && c->role == "editor") {
            if (data.isEmpty()) data = packState();
            send(d, {{"event", "state"}, {"rev", (qint64)rev_}, {"by", by}, {"what", what}, {"data", QString::fromLatin1(data)},
                     {"history", historyJson()}});
        } else if (c->subscribed) {
            send(d, {{"event", "changed"}, {"rev", (qint64)rev_}, {"what", what}});
        }
    }
}

// ---- joining -----------------------------------------------------------------------------------------------------

void Session::join(const QString& address, quint16 port, const QString& password, const QString& name) {
    if (mode_ != Off) leave();
    auto* s = new QTcpSocket;
    upstream_ = s;
    password_ = password;
    myName_ = name.isEmpty() ? QStringLiteral("Guest") : name;
    doc_.author = myName_.toStdString();
    mode_ = Joining;
    emit modeChanged();
    attach(s, true);
    connect(s, &QTcpSocket::errorOccurred, this, [this, s] {
        emit message(QStringLiteral("Session: %1").arg(s->errorString()));
        auto it = conns_.find(s);
        if (it != conns_.end()) drop(it->second.get());
    });
    s->connectToHost(address, port);
    emit message(QStringLiteral("Joining %1:%2 ...").arg(address).arg(port));
}

void Session::guestLine(const QJsonObject& o) {
    if (o.contains("hello")) {
        if (o["protocol"].toInt() != kProtocol) {
            emit message(QStringLiteral("The host's Forma speaks another session protocol"));
            leave();
            return;
        }
        const QByteArray nonce = QByteArray::fromBase64(o["nonce"].toString().toLatin1());
        send(upstream_, {{"auth", QString::fromLatin1(authCode(password_, nonce))}, {"name", myName_}, {"role", "editor"}});
        return;
    }
    if (o.contains("welcome")) {
        mode_ = Joined;
        myId_ = o["you"].toInt();
        rev_ = (quint64)o["rev"].toInteger();
        remotePeers_.clear();
        for (const auto& p : o["peers"].toArray()) {
            const QJsonObject po = p.toObject();
            remotePeers_[po["id"].toInt()] = {po["id"].toInt(), po["name"].toString(), po["role"].toString(), {}};
        }
        emit message(QStringLiteral("Joined the session"));
        emit modeChanged();
        emit peersChanged();
        return;
    }
    if (o.contains("error") && !o.contains("id")) {
        emit message(QStringLiteral("Session: %1").arg(o["error"].toString()));
        if (mode_ == Joining) leave();
        return;
    }
    const QString ev = o["event"].toString();
    if (ev == "state") {
        takeHistory(o);
        const quint64 rev = (quint64)o["rev"].toInteger();
        if (o["by"].toInt() == myId_ && myId_ != 0 && pendingCommits_ > 0) {   // the host took one of ours
            --pendingCommits_;
            rev_ = rev;
            return;
        }
        if (pendingCommits_ > 0) {   // ours will come back rejected: the latest state follows then
            queuedState_ = o;
            return;
        }
        if (doc_.inOp()) {
            queuedState_ = o;
            tryPending();
            return;
        }
        applyState(o);
        return;
    }
    if (ev == "rejected") {
        pendingCommits_ = std::max(0, pendingCommits_ - 1);
        emit message(QStringLiteral("\"%1\" was not taken: the model changed first. Your view now shows the shared model.")
                         .arg(o["what"].toString()));
        return;
    }
    if (ev == "peers") {
        std::map<int, Peer> keep = std::move(remotePeers_);
        remotePeers_.clear();
        for (const auto& p : o["peers"].toArray()) {
            const QJsonObject po = p.toObject();
            const int id = po["id"].toInt();
            if (id == myId_) continue;
            Peer peer{id, po["name"].toString(), po["role"].toString(), {}};
            if (keep.count(id)) peer.presence = keep[id].presence;
            remotePeers_[id] = peer;
        }
        emit peersChanged();
        return;
    }
    if (ev == "presence") {
        const int id = o["peer"].toInt();
        auto& p = remotePeers_[id];
        p.id = id;
        p.name = o["name"].toString();
        p.presence = o["data"].toObject();
        emit presenceChanged(id);
        return;
    }
    if (ev == "chat") {
        emit chat(o["from"].toString(), o["text"].toString());
        return;
    }
    if (o.contains("id") && o.contains("error")) emit message(QStringLiteral("Session: %1").arg(o["error"].toString()));
}

void Session::applyState(const QJsonObject& o) {
    ModelState st;
    QString err;
    if (!unpackState(o["data"].toString().toLatin1(), st, &err)) {
        emit message(QStringLiteral("Session: a model that would not read (%1)").arg(err));
        return;
    }
    applying_ = true;
    replaceKeepingOpen(doc_, std::move(st));
    doc_.clearHistory();   // (what was undoable here is not anymore: the shared model moved on)
    doc_.modified = true;
    applying_ = false;
    rev_ = (quint64)o["rev"].toInteger();
    doc_.notifySelection();
    doc_.notifyChanged();
    const QString by = o["by"].toInt() == 0 ? QString() : remotePeers_.count(o["by"].toInt()) ? remotePeers_[o["by"].toInt()].name : QString();
    const QString what = o["what"].toString();
    if (what != "join" && what != "resync" && !what.isEmpty())
        emit message(by.isEmpty() ? QStringLiteral("Session: %1").arg(what) : QStringLiteral("%1: %2").arg(by, what));
    notifySubscribers(what);
    emit stateReplaced();
}

void Session::sendOwnCommit(const QString& what) {
    if (mode_ != Joined || !upstream_) return;
    const quint64 base = rev_ + (quint64)pendingCommits_;
    ++pendingCommits_;
    send(upstream_, {{"commit", QJsonObject{{"base", (qint64)base}, {"what", what}, {"data", QString::fromLatin1(packState())}}}});
}

void Session::sendPresence(const QJsonObject& data) {
    if (mode_ == Joined) {
        send(upstream_, {{"presence", data}});
    } else if (mode_ == Hosting) {
        const QJsonObject ev{{"event", "presence"}, {"peer", 0}, {"name", myName_}, {"data", data}};
        for (auto& [d, c] : conns_)
            if (c->tcp && c->authed && c->role == "editor") send(d, ev);
    }
}

void Session::sendChat(const QString& text) {
    if (mode_ == Joined) {
        send(upstream_, {{"chat", text}});
    } else if (mode_ == Hosting) {
        const QJsonObject ev{{"event", "chat"}, {"from", myName_}, {"text", text}};
        for (auto& [d, c] : conns_)
            if (c->tcp && c->authed) send(d, ev);
    }
}

QJsonObject Session::historyJson() const {
    QJsonArray steps;
    for (const auto& h : doc_.history())
        steps.append(QJsonObject{{"name", QString::fromStdString(h.name)}, {"author", QString::fromStdString(h.author)}});
    return {{"steps", steps}, {"index", (int)doc_.historyIndex()}};
}

void Session::takeHistory(const QJsonObject& o) {
    if (!o.contains("history")) return;
    const QJsonObject h = o["history"].toObject();
    sharedHistory_.clear();
    for (const auto& v : h["steps"].toArray())
        sharedHistory_.push_back({v.toObject()["name"].toString().toStdString(), v.toObject()["author"].toString().toStdString()});
    sharedIndex_ = std::clamp(h["index"].toInt(), 0, (int)sharedHistory_.size());
    emit historyChanged();
}

std::vector<Document::HistoryEntry> Session::history() const { return mode_ == Joined ? sharedHistory_ : doc_.history(); }
int Session::historyIndex() const { return mode_ == Joined ? sharedIndex_ : (int)doc_.historyIndex(); }

void Session::requestHistoryJump(int index) {
    if (mode_ == Joined && upstream_) {
        send(upstream_, {{"id", "history"}, {"method", "history.jump"}, {"params", QJsonObject{{"index", index}}}});
        return;
    }
    if (index >= 0) doc_.jumpTo((size_t)index);
}

void Session::requestHistory(bool redo) {
    if (mode_ == Joined && upstream_) {
        send(upstream_, {{"id", "history"}, {"method", redo ? "history.redo" : "history.undo"}, {"params", QJsonObject()}});
        return;
    }
    if (redo) doc_.redo();
    else doc_.undo();
}

void Session::leave() {
    const Mode was = mode_;
    std::vector<Conn*> drops;
    for (auto& [dev, c] : conns_)
        if (c->tcp) drops.push_back(c.get());
    mode_ = Off;   // (drop() of the upstream does not announce it again)
    for (Conn* c : drops) drop(c);
    if (tcp_) {
        tcp_->close();
        tcp_.reset();
    }
    upstream_ = nullptr;
    remotePeers_.clear();
    sharedHistory_.clear();
    sharedIndex_ = 0;
    queuedCommits_.clear();
    queuedState_ = {};
    pendingCommits_ = 0;
    password_.clear();
    if (was != Off) {
        emit message(was == Hosting ? QStringLiteral("Stopped hosting") : QStringLiteral("Left the session"));
        emit modeChanged();
        emit peersChanged();
    }
}

} // namespace forma
