// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma native model format (.forma): open, documented JSON.
//
// {
//   "format": "Forma", "version": 1, "units": "meter", "up": "Z",
//   "materials": [ { "name", "color": [r,g,b,a], "opacity",
//                    "texture": { "mime", "width", "height", "data": base64 },
//                    optional PBR: "pbr", "baseStrength", "emission": [r,g,b,a], "flipNormalY", "blend",
//                    "maps": { "normal"|"metallic"|"roughness"|"occlusion"|"height"|"emission"|"opacity":
//                              { "strength", "texture": {...} } },
//                    optional custom shader: "shaderOn", "shader": GLSL text,
//                    "shaderProps": { name: [up to 4 numbers] } } ],
//   "vertices": [ [x,y,z], ... ],
//   "edges":    [ { "v": [a,b], "soft", "smooth", "hidden", "curve" } ],
//   "faces":    [ { "outer": [v...], "holes": [[v...]], "normal": [x,y,z], "hidden",
//                   "front": { "material", "uv": { "origin", "u", "v" } }, "back": {...} } ],
//   "guides":   [ { "kind": "line"|"point", "p": [..], "dir": [..] } ],
//   "components": [ { "name", "uid", "vertices", "edges", "faces", "nextCurve",
//                     "states": [ { "name", "vertices": [ids], "positions": [x,y,z,...],
//                                   "children": [ { "instance": index, "transform": [16] } ] } ] } ],
//   "instances":  [ { "component": index, "transform": [16 numbers, column-major
//                     4x4 component -> model or parent], "hidden",
//                     "parent": index of the component it is inside (always before "component"),
//                     "entity": { "classname", "targetname", "targets": [ { "name", "delay" } ], "startState",
//                                 "physics", "mass", "friction", "bounce",
//                                 "script": JavaScript, see io/EntityScript.h } } ],
//   "objects":  [ { "kind": "point"|"spot"|"directional"|"camera", "name", "pos", "target",
//                   "enabled", "color", "intensity", "range", "coneAngle", "softness",
//                   "fov", "perspective" } ],
//   "skeleton": { "bones": [ { "name", "parent": index, "head": [x,y,z], "tail": [x,y,z], "roll": radians,
//                              "physics": { "on", "stiffness", "damping", "gravity" } (a passive bone: it swings) } ],
//                 "bindings": [ { "instance": index, "bone": index } ]   (a part that follows a bone rigidly),
//                 "weights":  [ { "v": loose vertex index, "bones": [up to 4], "weights": [summing to 1] } ] },
//                 see core/Skeleton.h; Spatia avatars use its humanoid bone names
//   "view":     { application specific (camera, style; a prefab keeps its "thumbnail" here) }
// }
#pragma once

#include "core/Document.h"
#include "io/SceneCrypt.h"

#include <QJsonObject>
#include <QString>

#include <atomic>
#include <climits>
#include <functional>

namespace forma {

bool saveNative(const Document& doc, const QString& path, const QJsonObject& view, QString* error = nullptr);
// access: the password a protected scene opens with (SceneCrypt.h). The document keeps its key (Document::seal), and
// saveNative protects its file with it again.
bool loadNative(Document& doc, const QString& path, QJsonObject* view, QString* error = nullptr, SceneAccess* access = nullptr);
SceneKeyPtr sceneKeyOf(const Document& doc);   // (null: not protected)

// The same in parts, so a big world is read and written on a thread of its own while a window says how it goes:
// readModelFile and writeScena touch no document and nothing of the GUI (any thread); adoptModel and
// modelThumbnail (it draws) are the GUI thread's.
bool readModelFile(const QString& path, ModelState& state, QJsonObject* view, QString* error = nullptr, SceneAccess* access = nullptr);
void adoptModel(Document& doc, ModelState&& state, const QString& path, SceneKeyPtr key = nullptr);   // (what loadNative does with what it read)
QByteArray modelThumbnail(const ModelState& state);                         // (empty: none)
// key: protected with it (null: a plain .scena)
bool writeScena(const ModelState& state, const QString& path, const QJsonObject& view, const QByteArray& thumbnail, QString* error = nullptr,
                const SceneKeyPtr& key = nullptr);

// How far a load or a save has come (set it, and read it from another thread while it runs).
enum class IoStage { Reading, Model, Paint, Compressing, Writing };
struct IoProgress {
    std::atomic<int> stage{int(IoStage::Reading)};
    std::atomic<int> done{0}, total{0};   // the stage's items (total 0: not counted)
};
void setIoProgress(IoProgress* p);   // null (the default): nothing is told

// The whole model (mesh, materials, guides) as .forma JSON bytes and back;
// also used for the system clipboard.
// The display style in the file's "view" object.
QJsonObject styleToJson(const RenderStyle& s);
void styleFromJson(const QJsonObject& o, RenderStyle& s);

QByteArray modelToJson(const ModelState& state, const QJsonObject& view = {});
// Format 2 (what saveNative writes): a zip, model.json (the JSON above, version 2) and the files it names beside it:
// textures/ (each picture once), shaders/ (custom GLSL), lightmaps/ (baked shadows). A .forma is whole by itself.
// loadNative reads both (a zip, or the plain JSON of version 1).
QByteArray modelToPackage(const ModelState& state, const QJsonObject& view = {});
bool modelFromPackage(const QByteArray& zip, ModelState& state, QJsonObject* view = nullptr, QString* error = nullptr);
bool isPackage(const QByteArray& bytes);   // (a zip: a .scena, or a .forma of version 2)

// The formats as FORMATS.md (the ecosystem's root) declares them:
//   .scena    a zip: scene.json, body.forma, skeleton.spina, materials/*.materia, lightmaps/ (what saveNative writes)
//   .forma    a body: the shape alone (version 4: its meshes binary, core/BodyFile.h); versions 1 (everything, plain
//             JSON), 2 (a zip) and 3 (the shape, plain JSON) still read
//   .materia  a material: a zip, material.json and its pictures and shader
//   .spina    bones: the skeletons and their weights, for the same body
QByteArray modelToScena(const ModelState& state, const QJsonObject& view = {}, bool thumbnail = false);
bool scenaToJson(const QByteArray& zip, QByteArray& json, QString* error = nullptr);   // (put back together: the one model's JSON)
bool isScena(const QByteArray& bytes);
bool modelFromBytes(const QByteArray& bytes, ModelState& state, QJsonObject* view = nullptr, QString* error = nullptr);   // (any of them)
QByteArray modelToBody(const ModelState& state);
QByteArray materialToMateria(const Material& m, bool thumbnail = true);
// A picture kept in a .scena or a .materia (thumbnail.png), for the system's file previews: made when saving by the
// app that can draw it (Forma, Materia set these), read back by `forma --thumbnail`. Without a maker, none is kept.
// Its longer side, in pixels (file managers show up to 256, twice that on a screen of twice the density).
constexpr int kThumbnailSize = 512;
void setThumbnailMakers(std::function<QByteArray(const ModelState&)> model, std::function<QByteArray(const Material&)> material);
bool embeddedThumbnail(const QByteArray& zip, QByteArray& png);
// A file's thumbnail.png, from its zip directory alone (the rest not read): 1 it has one, 0 a zip (a .scena, a
// .forma of version 2) without one, -1 not a zip or not readable.
int fileThumbnailState(const QString& path);
// Adds thumbnail.png (stored, as the system's previews read it) to a zip that has none, every other byte of the file
// kept as it was; written whole or not at all (any thread). False, the file untouched, when it cannot.
bool addThumbnailToFile(const QString& path, const QByteArray& png, QString* error = nullptr);
bool materialFromMateria(const QByteArray& zip, Material& out, QString* error = nullptr);
QByteArray modelToSpina(const ModelState& state);
bool spinaIntoModel(const QByteArray& spinaJson, ModelState& state, QString* error = nullptr);   // (its bones on the model)
bool modelFromJson(const QByteArray& json, ModelState& state, QJsonObject* view = nullptr, QString* error = nullptr);

// A material's node graph (Materia's) as JSON and back: { "nodes": [...], "links": [[from, out, to, in], ...] }.
QJsonObject graphToJson(const MaterialGraph& g);
MaterialGraph graphFromJson(const QJsonObject& o);   // (capped and checked: a file is never trusted)

// One material as JSON (also the content of a library .fmat file).
QJsonObject materialToJson(const Material& m);
Material materialFromJson(const QJsonObject& o);

// Serialises a mesh + materials subset (used for clipboard).
QJsonObject meshToJson(const Mesh& mesh);
// (materials: the model's; a mask's past them are none)
bool meshFromJson(const QJsonObject& o, Mesh& mesh, int materials = INT_MAX);

} // namespace forma
