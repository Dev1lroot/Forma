// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - the command API: everything a script, an agent or a collaborator can ask of a model.
//
// A call is a method name and a JSON object of parameters; the answer is a JSON value, or an error.
// The same calls are reachable from:
//   * a running Forma (io/Session.h): its local socket, and the LAN session when one is hosted;
//   * JavaScript (script.eval): forma.call("mesh.polygon", {...}), or forma.mesh.polygon({...});
//   * tools/forma-api, a command-line client.
// API.md lists every method with its parameters (api.help gives the same list at run time).
//
// Every method that changes the model is one step in the undo history ("API: <method>"). Calls made
// between op.begin and op.commit, and everything one script.eval does, are a single step.
// Coordinates are in meters, Z up; ids are the model's own (vertex, edge, face, instance, material).
#pragma once

#include "core/Document.h"

#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QStringList>

#include <functional>
#include <map>

namespace forma {

class Api {
public:
    explicit Api(Document& doc);
    ~Api();

    // What a method does: answers a value, or fails with *error set (then the edit is undone).
    using Fn = std::function<QJsonValue(const QJsonObject& params, QString* error)>;
    struct Method {
        QString params;   // short description of the parameters, e.g. "{faces:[id], distance:m}"
        QString doc;      // one line
        bool edits = false;   // changes the model: wrapped in its own undo step
        Fn fn;
        bool files = false;   // local callers only (reads or writes files on this machine, ...): refused to remote ones
    };

    // Calls a method. On failure returns a null value and sets *error.
    QJsonValue call(const QString& method, const QJsonObject& params, QString* error);
    // A whole request {"method", "params"}; answers {"result"} or {"error"}, with the request's "id" echoed.
    QJsonObject handle(const QJsonObject& request);

    // More methods (the application adds those that need a window: view.screenshot, view.camera).
    void add(const QString& name, Method m);
    bool has(const QString& name) const { return methods_.count(name) > 0; }
    QStringList names() const;
    const std::map<QString, Method>& methods() const { return methods_; }

    // Called after a method changed the model (the application redraws, the session sends it on).
    std::function<void(const QString& method)> onEdited;

    Document& doc() { return doc_; }

    // Steps op.begin started that are still open; cancelOps throws the last n of them away (their caller is gone).
    int openOps() const { return explicitOps_; }
    void cancelOps(int n);

    // While a remote caller (a LAN peer) is being answered: methods that touch files are refused, also from scripts.
    bool remote() const { return remote_; }
    struct RemoteScope {
        Api& a;
        bool was;
        explicit RemoteScope(Api& api) : a(api), was(api.remote_) { a.remote_ = true; }
        ~RemoteScope() { a.remote_ = was; }
    };

private:
    void addBuiltins();
    QJsonValue evalScript(const QString& code, QString* error);
    Document& doc_;
    std::map<QString, Method> methods_;
    int explicitOps_ = 0;   // op.begin without its op.commit yet
    bool remote_ = false;
};

} // namespace forma
