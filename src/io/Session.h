// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - sessions: the local API socket, and collaboration over the LAN.
//
// Wire format (both): one JSON object per line, UTF-8, "\n"-terminated.
//   request   {"id": any, "method": "mesh.polygon", "params": {...}}
//   answer    {"id": same, "result": ...}  or  {"id": same, "error": "text"}
//   event     {"event": "...", ...}        sent by Forma, unasked
//
// Local API: a socket only this user can open ($XDG_RUNTIME_DIR/forma-api.sock, or forma-api-<pid>.sock when
// another Forma has that one). No password. {"subscribe": true} asks for {"event":"changed","rev","what"} after
// every change; {"name": "..."} says who the changes a client makes are credited to (else "API").
//
// LAN session: one Forma hosts (a TCP port and a password); others join, as editors (other Formas) or as API
// clients (scripts, agents on another machine). Joining:
//   host  -> {"hello":"forma", "protocol":1, "nonce": base64, "session": name}
//   peer  -> {"auth": hex HMAC-SHA256(key = password, message = nonce), "name": "...", "role": "editor"|"api"}
//   host  -> {"welcome": true, "you": peer id, "rev": n, "peers": [{id, name, role}]}   or {"error"} and it closes
// The host's model is the one that counts. Every change to it (its own, or a peer's) makes a new revision, sent to
// every editor whole: {"event":"state", "rev", "by", "what", "data": base64 .forma package (format 2),
// "history": {"steps": [{name, author}], "index"}}. Each step is credited to who made it (Document::author).
// An editor sends its own changes the same way: {"commit": {"base": rev it started from, "what", "data"}}; the host
// takes it when nothing came in between (base = its revision), otherwise answers {"event":"rejected"} and the
// editor gets the latest state. Peers can also send requests (any API method that does not touch the host's files),
// {"presence": {...}} (relayed as {"event":"presence","peer","name","data"}) and {"chat": text} (relayed alike).
// The traffic is not encrypted: use it on a network you trust.
#pragma once

#include "Api.h"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>

#include <map>
#include <memory>

class QIODevice;
class QLocalServer;
class QTcpServer;
class QTcpSocket;
class QTimer;

namespace forma {

// On Windows a program using forma_io must import Session: its signals are found by address, and a function
// called through MinGW's auto-export thunk has another address than in the DLL, so a connect() from the program
// would never fire. (No dllexport on the DLL side: that would turn MinGW's export of every symbol off.)
#if defined(_WIN32) && !defined(FORMA_IO_BUILDING)
#define FORMA_IO_IMPORT __declspec(dllimport)
#else
#define FORMA_IO_IMPORT
#endif

class FORMA_IO_IMPORT Session : public QObject {
    Q_OBJECT
public:
    Session(Document& doc, Api& api, QObject* parent = nullptr);
    ~Session() override;

    // -- local API
    bool startLocalApi(QString* error = nullptr, const QString& path = {});
    void stopLocalApi();
    bool localApiRunning() const;
    QString localApiPath() const { return localPath_; }

    // -- LAN
    enum Mode { Off, Hosting, Joining, Joined };
    Mode mode() const { return mode_; }
    bool host(quint16 port, const QString& password, const QString& name, QString* error = nullptr);
    void join(const QString& address, quint16 port, const QString& password, const QString& name);
    void leave();   // stops hosting, or leaves the session
    quint16 port() const;
    quint64 revision() const { return rev_; }
    struct Peer {
        int id = 0;
        QString name, role;
        QJsonObject presence;
    };
    // The others in the session (for a host: who joined; for an editor: the host and the other editors).
    std::vector<Peer> peers() const;
    QString myName() const { return myName_; }
    void sendPresence(const QJsonObject& data);
    void sendChat(const QString& text);
    // An editor's Undo/Redo: done by the host, on the shared model.
    void requestHistory(bool redo);
    // Undo or redo until `index` steps are done (the History panel): on the host's model when joined.
    void requestHistoryJump(int index);
    // The history of the model being worked on, each step with who made it: the host's when joined, else ours.
    std::vector<Document::HistoryEntry> history() const;
    int historyIndex() const;

    // A key for authenticating: HMAC-SHA256(password, nonce) as hex.
    static QByteArray authCode(const QString& password, const QByteArray& nonce);

signals:
    void modeChanged();
    void peersChanged();
    void message(const QString& text);   // for the log and the status bar
    void stateReplaced();                // an editor got the shared model
    void presenceChanged(int peer);
    void historyChanged();               // (joined: the host's history changed)
    void chat(const QString& from, const QString& text);

private:
    struct Conn;
    void attach(QIODevice* dev, bool tcp);
    void onLine(Conn& c, const QByteArray& line);
    void hostLine(Conn& c, const QJsonObject& o);
    void guestLine(const QJsonObject& o);
    void send(QIODevice* dev, const QJsonObject& o);
    void broadcastState(const QString& what, int by);
    void notifySubscribers(const QString& what);
    void scheduleBroadcast(const QString& what);
    void sendOwnCommit(const QString& what);
    void applyState(const QJsonObject& o);
    void drop(Conn* c);
    void afterHistory(const std::string& what);
    QJsonArray peerList(int except) const;
    QJsonObject historyJson() const;
    void takeHistory(const QJsonObject& o);
    QByteArray packState() const;
    bool unpackState(const QByteArray& b64, ModelState& out, QString* err) const;
    void tryPending();
    void flushNow();   // (sends the change waiting for flush_ now)

    Document& doc_;
    Api& api_;
    std::function<void(const std::string&)> prevHistory_;
    std::unique_ptr<QLocalServer> local_;
    QString localPath_;
    std::unique_ptr<QTcpServer> tcp_;
    std::map<QIODevice*, std::unique_ptr<Conn>> conns_;
    QPointer<QTcpSocket> upstream_;   // an editor's line to the host
    Mode mode_ = Off;
    QString password_, myName_;
    quint64 rev_ = 0;
    int nextPeer_ = 1;
    int myId_ = 0;
    std::map<int, Peer> remotePeers_;   // an editor's view of the others
    std::vector<Document::HistoryEntry> sharedHistory_;   // an editor's copy of the host's history
    int sharedIndex_ = 0;
    bool applying_ = false;             // replacing the model with one from the session (not an edit of ours)
    int pendingCommits_ = 0;            // an editor's changes the host has not answered yet
    QJsonObject queuedState_;           // came in while a tool was in the middle of an edit
    std::vector<std::pair<int, QJsonObject>> queuedCommits_;   // the host's, likewise
    QString broadcastWhat_;
    int broadcastBy_ = 0;
    QTimer* flush_ = nullptr;
    QTimer* retry_ = nullptr;
};

} // namespace forma
