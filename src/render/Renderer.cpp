// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Renderer.h"
#include <cstring>

#include "core/Components.h"
#include "core/Solids.h"
#include "core/SurfaceGen.h"
#include "core/SurfaceMesh.h"
#include "core/Triangulate.h"
#include "io/ImageUtil.h"

#include <QOpenGLShaderProgram>

#include <algorithm>
#include <limits>
#include <functional>
#include <cmath>
#include <numeric>
#include <unordered_map>

namespace forma {

namespace {

const char* kFaceVS = R"(#version 330 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNormal;
layout(location=2) in vec2 aUvF;
layout(location=3) in vec2 aUvB;
layout(location=4) in vec4 aColF;
layout(location=5) in vec4 aColB;
layout(location=6) in vec4 aSurf;   // what the material's surface made it: layer, part, seed, height (core/SurfaceGen)
layout(location=7) in vec2 aAtlas;  // Bake Materials: where it is on the page being baked
layout(location=8) in vec2 aMaskUv;      // Texture Brush paint (core/PaintMask.h): its texel on the face's mask (from
layout(location=9) in vec4 aMaskSel;     // its tiles' box on the page), which channel is this layer's material,
layout(location=10) in vec4 aMaskBelow;  // which hold materials up to it (x < 0: the colour painted over them),
layout(location=11) in vec4 aMaskRegion; // where its tiles are in the index: first, tiles across, down
centroid out vec2 vMaskUv; out vec4 vMaskSel; out vec4 vMaskBelow; flat out vec4 vMaskRegion;
uniform mat4 uMVP;
uniform mat4 uModel;
uniform mat3 uNrm; // normal matrix of the model transform
uniform bool uBake;
out vec3 vN; out vec3 vWorld; out vec2 vUvF; out vec2 vUvB; out vec4 vColF; out vec4 vColB; out vec4 vSurf;
void main() {
    vN = uNrm * aNormal; vUvF = aUvF; vUvB = aUvB; vColF = aColF; vColB = aColB; vSurf = aSurf;
    vMaskUv = aMaskUv; vMaskSel = aMaskSel; vMaskBelow = aMaskBelow; vMaskRegion = aMaskRegion;
    vWorld = (uModel * vec4(aPos, 1.0)).xyz;
    gl_Position = uBake ? vec4(aAtlas * 2.0 - 1.0, 0.0, 1.0) : uMVP * vec4(aPos, 1.0);
}
)";

// kFaceVS for a custom shader that moves its surface: its displace() runs on each vertex, in the world (core/
// Material.h: shaderVertexDecls, shaderVertexCode). Its own code keeps its line numbers (string 1).
std::string displaceVertexSource(const std::string& user) {
    std::string src = R"(#version 330 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNormal;
layout(location=2) in vec2 aUvF;
layout(location=3) in vec2 aUvB;
layout(location=4) in vec4 aColF;
layout(location=5) in vec4 aColB;
layout(location=6) in vec4 aSurf;
layout(location=7) in vec2 aAtlas;
layout(location=8) in vec2 aMaskUv;
layout(location=9) in vec4 aMaskSel;
layout(location=10) in vec4 aMaskBelow;
layout(location=11) in vec4 aMaskRegion;
centroid out vec2 vMaskUv; out vec4 vMaskSel; out vec4 vMaskBelow; flat out vec4 vMaskRegion;
uniform mat4 uModel;
uniform mat4 uViewProj;
uniform mat3 uNrm;
uniform bool uBake;
out vec3 vN; out vec3 vWorld; out vec2 vUvF; out vec2 vUvB; out vec4 vColF; out vec4 vColB; out vec4 vSurf;
)";
    src += forma::shaderVertexDecls();
    src += "#line 1 1\n" + forma::shaderVertexCode(user) + "\n#line 1 2\n";
    src += R"(void main() {
    vUvF = aUvF; vUvB = aUvB; vColF = aColF; vColB = aColB; vSurf = aSurf;
    vMaskUv = aMaskUv; vMaskSel = aMaskSel; vMaskBelow = aMaskBelow; vMaskRegion = aMaskRegion;
    Vertex v;
    v.position = (uModel * vec4(aPos, 1.0)).xyz;
    v.normal = normalize(uNrm * aNormal);
    v.uv = aUvF;
    v.pinned = aSurf.y < 0.5 ? aSurf.z : 0.0;   // (a cut surface's vertex: its seed says it is pinned)
    if (!uBake) displace(v);
    vWorld = v.position;
    vN = v.normal;
    gl_Position = uBake ? vec4(aAtlas * 2.0 - 1.0, 0.0, 1.0) : uViewProj * vec4(v.position, 1.0);
}
)";
    return src;
}

// Sun shadows (1 = lit, 0 = in shadow). The point is pushed along its normal
// by the bias to avoid self-shadowing acne.
//  * uShadowMap: the whole model, 3x3 PCF (the editor's shadows).
//  * uNearMap (Game Mode, "real" shadows): a sharp map of the area around the
//    camera, filtered with percentage-closer soft shadows: a blocker search
//    finds how far the caster is from the receiver, and the filter widens
//    with it, so shadows are crisp where objects touch the ground and soften
//    with distance like the sun's (contact hardening). A per-pixel rotated
//    Poisson disc hides the sampling pattern. It blends into the whole-model
//    map at its border.
#define GS_SHADOW_GLSL R"(
uniform bool uShadows;
uniform mat4 uLightVP;
uniform float uShadowBias;
uniform sampler2DShadow uShadowMap;
uniform bool uNearOn;
uniform mat4 uNearVP;
uniform float uNearBias;
uniform float uPenumbra;     // filter radius (map uv) per unit of depth between caster and receiver
uniform float uShadowSearch; // blocker search radius (map uv)
uniform sampler2DShadow uNearMap;
uniform sampler2D uNearDepth; // the same map, raw depths for the blocker search
const vec2 kPoisson[16] = vec2[](
    vec2(-0.94201624, -0.39906216), vec2(0.94558609, -0.76890725), vec2(-0.09418410, -0.92938870), vec2(0.34495938, 0.29387760),
    vec2(-0.91588581, 0.45771432), vec2(-0.81544232, -0.87912464), vec2(-0.38277543, 0.27676845), vec2(0.97484398, 0.75648379),
    vec2(0.44323325, -0.97511554), vec2(0.53742981, -0.47373420), vec2(-0.26496911, -0.41893023), vec2(0.79197514, 0.19090188),
    vec2(-0.24188840, 0.99706507), vec2(-0.81409955, 0.91437590), vec2(0.19984126, 0.78641367), vec2(0.14383161, -0.14100790));
float shadowFar(vec3 p, vec3 n) {
    vec4 c = uLightVP * vec4(p + n * uShadowBias, 1.0);
    vec3 s = c.xyz / c.w * 0.5 + 0.5;
    if (s.x <= 0.0 || s.x >= 1.0 || s.y <= 0.0 || s.y >= 1.0 || s.z >= 1.0) return 1.0;
    vec2 texel = 1.0 / vec2(textureSize(uShadowMap, 0));
    float sum = 0.0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) sum += texture(uShadowMap, vec3(s.xy + vec2(x, y) * texel, s.z));
    return sum / 9.0;
}
float shadowSoft(vec3 s) {
    float texel = 1.0 / float(textureSize(uNearMap, 0).x);
    float a = 6.2831853 * fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    mat2 R = mat2(cos(a), sin(a), -sin(a), cos(a));
    // Blocker search over the widest penumbra this map allows.
    float search = clamp(uShadowSearch, 3.0 * texel, 40.0 * texel);
    float blockers = 0.0, sumDepth = 0.0;
    for (int i = 0; i < 16; ++i) {
        float d = texture(uNearDepth, s.xy + R * kPoisson[i] * search).r;
        if (d < s.z - 1e-4) { sumDepth += d; blockers += 1.0; }
    }
    if (blockers < 0.5) return 1.0;
    float gap = s.z - sumDepth / blockers;
    float radius = clamp(gap * uPenumbra, 1.2 * texel, 40.0 * texel);
    float lit = 0.0;
    for (int i = 0; i < 16; ++i) lit += texture(uNearMap, vec3(s.xy + R * kPoisson[i] * radius, s.z));
    return lit / 16.0;
}
// --- Cinematic: ray traced shadows (RayScene.h has the data layout) ---
uniform bool uRtOn;
uniform samplerBuffer uRtNodes, uRtTris, uRtScene; // uRtScene: the instance tree, then the instances from uRtInstBase
uniform int uRtInstBase;
uniform float uRtEps;         // ray start offset (m)
uniform vec3 uRtSun;          // towards the sun
uniform float uRtSunRadius;   // the sun disc's size (tangent of its angular radius)
float rtNoise() { return fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))); }
bool rtBox(vec3 o, vec3 inv, vec3 lo, vec3 hi, float tmax) {
    vec3 t0 = (lo - o) * inv, t1 = (hi - o) * inv;
    vec3 tn = min(t0, t1), tf = max(t0, t1);
    return max(max(tn.x, tn.y), max(tn.z, 0.0)) <= min(min(tf.x, tf.y), min(tf.z, tmax));
}
vec3 rtInv(vec3 d) { return 1.0 / mix(d, vec3(1e-20), lessThan(abs(d), vec3(1e-20))); }
bool rtMesh(vec3 o, vec3 d, float tmax, int root) {
    vec3 inv = rtInv(d);
    int stack[32];
    int sp = 0;
    stack[sp++] = root;
    while (sp > 0) {
        int n = stack[--sp];
        vec4 a = texelFetch(uRtNodes, 2 * n), b = texelFetch(uRtNodes, 2 * n + 1);
        if (!rtBox(o, inv, a.xyz, b.xyz, tmax)) continue;
        int count = int(b.w + 0.5), idx = int(a.w + 0.5);
        if (count > 0) {
            for (int i = 0; i < count; ++i) {
                int t = 3 * (idx + i);
                vec3 v0 = texelFetch(uRtTris, t).xyz, e1 = texelFetch(uRtTris, t + 1).xyz, e2 = texelFetch(uRtTris, t + 2).xyz;
                vec3 pv = cross(d, e2);
                float det = dot(e1, pv);
                if (abs(det) < 1e-14) continue;
                float id = 1.0 / det;
                vec3 sv = o - v0;
                float u = dot(sv, pv) * id;
                if (u < 0.0 || u > 1.0) continue;
                vec3 q = cross(sv, e1);
                float v = dot(d, q) * id;
                if (v < 0.0 || u + v > 1.0) continue;
                float th = dot(e2, q) * id;
                if (th > uRtEps * 0.25 && th < tmax) return true;
            }
        } else if (sp < 30) {
            stack[sp++] = idx;
            stack[sp++] = idx + 1;
        }
    }
    return false;
}
// Anything between o and o + d * tmax (d unit length)?
bool rtOccluded(vec3 o, vec3 d, float tmax) {
    vec3 inv = rtInv(d);
    int stack[24];
    int sp = 0;
    stack[sp++] = 0;
    while (sp > 0) {
        int n = stack[--sp];
        vec4 a = texelFetch(uRtScene, 2 * n), b = texelFetch(uRtScene, 2 * n + 1);
        if (!rtBox(o, inv, a.xyz, b.xyz, tmax)) continue;
        int count = int(b.w + 0.5), idx = int(a.w + 0.5);
        if (count > 0) {
            for (int i = 0; i < count; ++i) {
                int k = uRtInstBase + 4 * (idx + i);
                vec4 r0 = texelFetch(uRtScene, k), r1 = texelFetch(uRtScene, k + 1), r2 = texelFetch(uRtScene, k + 2);
                int root = int(texelFetch(uRtScene, k + 3).x + 0.5);
                vec3 lo = vec3(dot(r0.xyz, o) + r0.w, dot(r1.xyz, o) + r1.w, dot(r2.xyz, o) + r2.w);
                vec3 ld = vec3(dot(r0.xyz, d), dot(r1.xyz, d), dot(r2.xyz, d));
                if (rtMesh(lo, ld, tmax, root)) return true;
            }
        } else if (sp < 22) {
            stack[sp++] = idx;
            stack[sp++] = idx + 1;
        }
    }
    return false;
}
// Soft sun shadow: rays spread over the sun's disc.
float rtSun(vec3 p, vec3 n) {
    vec3 o = p + n * uRtEps;
    vec3 t1 = normalize(cross(uRtSun, abs(uRtSun.z) < 0.95 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0)));
    vec3 t2 = cross(uRtSun, t1);
    float j = rtNoise(), lit = 0.0;
    for (int r = 0; r < 4; ++r) {
        float a = (j + float(r) * 0.25) * 6.2831853, rad = uRtSunRadius * sqrt(fract(j * 7.31 + float(r) * 0.37 + 0.11));
        vec3 L = normalize(uRtSun + (t1 * cos(a) + t2 * sin(a)) * rad);
        if (dot(L, n) > 0.0 && !rtOccluded(o, L, 1e7)) lit += 1.0;
    }
    return lit * 0.25;
}
// The shadow maps only (one hard look; light rays sample this many times).
float shadowMapHard(vec3 p) {
    if (uNearOn) {
        vec4 c = uNearVP * vec4(p, 1.0);
        vec3 s = c.xyz / c.w * 0.5 + 0.5;
        if (s.x > 0.0 && s.x < 1.0 && s.y > 0.0 && s.y < 1.0 && s.z < 1.0) return texture(uNearMap, s);
    }
    vec4 c = uLightVP * vec4(p, 1.0);
    vec3 s = c.xyz / c.w * 0.5 + 0.5;
    if (s.x <= 0.0 || s.x >= 1.0 || s.y <= 0.0 || s.y >= 1.0 || s.z >= 1.0) return 1.0;
    return texture(uShadowMap, s);
}
float shadowAt(vec3 p, vec3 n) {
    if (uRtOn) return rtSun(p, n);
    if (!uNearOn) return shadowFar(p, n);
    vec4 c = uNearVP * vec4(p + n * uNearBias, 1.0);
    vec3 s = c.xyz / c.w * 0.5 + 0.5;
    float edge = min(min(s.x, 1.0 - s.x), min(s.y, 1.0 - s.y));
    if (edge <= 0.0 || s.z >= 1.0) return shadowFar(p, n);
    float w = smoothstep(0.0, 0.08, edge);
    float near = shadowSoft(s);
    return w >= 1.0 ? near : mix(shadowFar(p, n), near, w);
}
)"

// World light sources (no shadows): the radiance arriving at p and the direction
// towards the light.
#define GS_LIGHTS_GLSL R"(
uniform int uLightCount;
uniform vec3 uLightPos[16];
uniform vec3 uLightDir[16];    // towards the light (directional and spot)
uniform vec3 uLightColor[16];
uniform vec4 uLightParam[16];  // type (0 point, 1 spot, 2 directional), range, cos outer, cos inner
vec3 lightAt(int i, vec3 p, out vec3 L) {
    int type = int(uLightParam[i].x + 0.5);
    if (type == 2) { L = uLightDir[i]; return uLightColor[i]; }
    vec3 d = uLightPos[i] - p;
    float dist = max(length(d), 1e-4);
    L = d / dist;
    float k = dist / max(uLightParam[i].y, 1e-3);
    k = clamp(1.0 - k * k * k * k, 0.0, 1.0);
    float a = k * k / max(dist * dist, 0.01);
    if (type == 1) a *= smoothstep(uLightParam[i].z, uLightParam[i].w, dot(L, uLightDir[i]));
    return uLightColor[i] * a;
}
// Cinematic: how much of light i reaches p (ray traced, soft from the
// light's size); 1 otherwise.
uniform int uRtLights;        // lights that cast ray traced shadows (the first ones)
uniform float uRtLightSize;   // radius of a point or spot light (m)
float lightShadow(int i, vec3 p, vec3 n) {
    if (!uRtOn || i >= uRtLights) return 1.0;
    int type = int(uLightParam[i].x + 0.5);
    vec3 o = p + n * uRtEps;
    if (type == 2) return rtOccluded(o, uLightDir[i], 1e7) ? 0.0 : 1.0;
    float j = rtNoise(), lit = 0.0;
    for (int r = 0; r < 2; ++r) {
        float a = (j + float(r) * 0.5) * 6.2831853, z = fract(j * 3.7 + float(r) * 0.5) * 2.0 - 1.0;
        vec3 jit = vec3(sqrt(1.0 - z * z) * cos(a), sqrt(1.0 - z * z) * sin(a), z) * uRtLightSize;
        vec3 d = uLightPos[i] + jit - o;
        float dist = length(d);
        if (dist < 1e-4) { lit += 1.0; continue; }
        if (!rtOccluded(o, d / dist, dist - uRtEps)) lit += 1.0;
    }
    return lit * 0.5;
}
)"

// Texture Brush paint (core/PaintMask.h): a layer drawn over a face's painted tiles shows its material as much as
// the mask says (over the materials below it, in id order, as maskLayerAlpha), or the colour painted over them.
#define GS_MASK_GLSL R"(
centroid in vec2 vMaskUv;   // (multisampling: shaded where a pixel's samples on the face are, not at its centre off it)
in vec4 vMaskSel; in vec4 vMaskBelow; flat in vec4 vMaskRegion;
uniform bool uMask;
uniform sampler2D uMaskTex;     // the page: its cover for a material's layer, its colour for the colour's
uniform sampler2D uMaskIndex;   // the tiles' cells on it
const float kMaskTileF = 64.0, kMaskCellF = 66.0, kMaskPageF = 2112.0;
vec4 maskTexel() {
    vec2 tile = floor(vMaskUv / kMaskTileF);
    if (tile.x < 0.0 || tile.y < 0.0 || tile.x >= vMaskRegion.y || tile.y >= vMaskRegion.z) return vec4(0.0);
    int i = int(vMaskRegion.x) + int(tile.y) * int(vMaskRegion.y) + int(tile.x);
    int w = textureSize(uMaskIndex, 0).x;
    vec4 e = texelFetch(uMaskIndex, ivec2(i % w, i / w), 0);
    if (e.a < 0.5) return vec4(0.0);
    vec2 cell = floor(e.rg * 255.0 + 0.5);
    // (level 0: the place on the page jumps from a tile to the next, which would make a level of detail of nothing)
    return textureLod(uMaskTex, (cell * kMaskCellF + 1.0 + vMaskUv - tile * kMaskTileF) / kMaskPageF, 0.0);
}
vec4 maskPaint(vec4 c) {
    if (!uMask) return c;
    vec4 m = maskTexel();
    if (vMaskBelow.x < -0.5) return vec4(m.rgb, c.a * m.a);
    float cum = dot(m, vMaskBelow) + max(0.0, 1.0 - (m.r + m.g + m.b + m.a));
    return vec4(c.rgb, c.a * (cum > 1e-4 ? dot(m, vMaskSel) / cum : 0.0));
}
)"

const char* kFaceFS = "#version 330 core\n" GS_SHADOW_GLSL GS_LIGHTS_GLSL GS_MASK_GLSL R"(
in vec3 vN; in vec3 vWorld; in vec2 vUvF; in vec2 vUvB; in vec4 vColF; in vec4 vColB;
uniform bool uTexF; uniform bool uTexB;
uniform sampler2D uSamF; uniform sampler2D uSamB;
uniform int uMode;          // 0 material colours, 2 hidden line, 3 monochrome (images: uTexF/uTexB, either way)
uniform vec4 uBg; uniform vec4 uMonoF; uniform vec4 uMonoB;
uniform vec3 uLight; uniform float uAlpha; uniform float uFade;
uniform bool uSunOn; uniform vec3 uSunColor; uniform vec3 uSkyAmbient; uniform vec3 uGroundAmbient;
out vec4 fragColor;
void main() {
    bool front = gl_FrontFacing;
    vec3 n = normalize(vN);
    if (!front) n = -n;
    if (uMode == 2) { fragColor = vec4(mix(uBg.rgb, vec3(1.0), uFade), uAlpha); return; }
    vec4 base = front ? vColF : vColB;
    // A back side with nothing painted on it (alpha flagged negative): white
    // dots over it, staggered, every 6 pixels.
    bool plainBack = !front && vColB.a < 0.0;
    if (base.a < 0.0) base.a = 1.0;
    if (plainBack) {
        ivec2 p = ivec2(gl_FragCoord.xy);
        ivec2 q = ivec2((p.x + ((p.y / 6) % 2) * 3) % 6, p.y % 6);
        if (q.x < 2 && q.y < 2) { fragColor = vec4(1.0, 1.0, 1.0, base.a * uAlpha); return; }
    }
    if (uMode == 3) base = front ? uMonoF : uMonoB;
    if (front && uTexF) base = vec4(texture(uSamF, vUvF).rgb, base.a);
    if (!front && uTexB) base = vec4(texture(uSamB, vUvB).rgb, base.a);
    base = maskPaint(base);
    float diff = max(dot(n, uLight), 0.0);
    vec3 extra = vec3(0.0);
    for (int i = 0; i < uLightCount; ++i) {
        vec3 L;
        vec3 c = lightAt(i, vWorld, L);
        float nl = max(dot(n, L), 0.0);
        if (nl > 0.0 && dot(c, c) > 1e-8) extra += c * nl * lightShadow(i, vWorld, n);
    }
    if (uSunOn) {
        // Light from the sky above and bounced off the ground, plus the sun.
        vec3 lit = mix(uGroundAmbient, uSkyAmbient, n.z * 0.5 + 0.5);
        float sh = (uShadows && diff > 0.0) ? shadowAt(vWorld, n) : 1.0;
        lit += uSunColor * diff * sh + extra;
        fragColor = vec4(mix(min(base.rgb * lit, vec3(1.0)), vec3(1.0), uFade), base.a * uAlpha);
        return;
    }
    float light = 0.60 + 0.40 * diff;
    if (uShadows) light = 0.50 + 0.50 * diff * (diff > 0.0 ? shadowAt(vWorld, n) : 1.0);
    fragColor = vec4(mix(min(base.rgb * (light + extra), vec3(1.0)), vec3(1.0), uFade), base.a * uAlpha);
}
)";

// What every surface shader can call: mt_tex() samples a map with the material's variation (its tiles shifted at
// random, blended so no seam shows and its contrast kept), srf_hash/srf_noise are random numbers.
#define SURFACE_HELPERS_GLSL R"(
uniform vec4 uVary;   // tiles shifted (1), their seed, colour variation 0 .. 1, its patches' size in tiles
float srf_hash(vec2 p) { vec3 q = fract(vec3(p.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
vec2 srf_hash2(vec2 p) { return vec2(srf_hash(p), srf_hash(p + vec2(17.31, 5.17))); }
// a grass card's blades (Forma's Surface, part 3): s across it 0 .. 1, t up it 0 .. 1, its own seed. 1 on a blade
// (shade: that blade's own brightness), 0 between them
float srf_blades(float s, float t, float seed, out float shade) {
    float hit = 0.0;
    shade = 1.0;
    float px = fwidth(s) * 0.6;   // (a blade never thinner than about a pixel: far off they would vanish, not thin out)
    for (int k = 0; k < 36; ++k) {
        vec2 h = srf_hash2(vec2(float(k) * 1.618 + seed * 113.7, seed * 71.3 - float(k) * 0.37));
        float h3 = srf_hash(vec2(float(k) * 7.13 + seed * 29.1, 3.7));
        float top = 0.35 + 0.65 * h.y;
        if (t > top) continue;
        float q = t / top;
        float x = 0.04 + 0.92 * h.x + (h3 - 0.5) * 0.25 * q * q;   // its root, and bending over to one side
        float w = max(0.0075 * pow(1.0 - q, 0.6) + 0.001, px * (1.0 - q * 0.5));              // wide at its root, to a point
        if (abs(s - x) < w) { hit = 1.0; shade = mix(0.85, 1.3, h3) * mix(1.0, 0.85, step(0.5, fract(h.x * 7.0)) * (1.0 - abs(s - x) / w)); }
    }
    return hit;
}
float srf_noise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(srf_hash(i), srf_hash(i + vec2(1.0, 0.0)), f.x), mix(srf_hash(i + vec2(0.0, 1.0)), srf_hash(i + vec2(1.0, 1.0)), f.x), f.y);
}
vec4 mt_tex(sampler2D t, vec2 uv) {
    if (uVary.x < 0.5) return texture(t, uv);
    vec2 dx = dFdx(uv), dy = dFdy(uv);
    vec2 g = uv - 0.5, i = floor(g), f = smoothstep(0.2, 0.8, g - i);
    vec2 sd = vec2(uVary.y, uVary.y * 1.7);
    vec4 c00 = textureGrad(t, uv + srf_hash2(i + sd), dx, dy);
    vec4 c10 = textureGrad(t, uv + srf_hash2(i + vec2(1.0, 0.0) + sd), dx, dy);
    vec4 c01 = textureGrad(t, uv + srf_hash2(i + vec2(0.0, 1.0) + sd), dx, dy);
    vec4 c11 = textureGrad(t, uv + srf_hash2(i + vec2(1.0, 1.0) + sd), dx, dy);
    vec4 w = vec4((1.0 - f.x) * (1.0 - f.y), f.x * (1.0 - f.y), (1.0 - f.x) * f.y, f.x * f.y);
    vec4 c = c00 * w.x + c10 * w.y + c01 * w.z + c11 * w.w;
    vec4 mean = textureLod(t, uv, 12.0);   // (blends keep the picture's contrast: no grey smudges where tiles meet)
    return clamp(mean + (c - mean) * mix(1.0, inversesqrt(dot(w, w)), 0.75), 0.0, 1.0);
}
)"

// Physically based shading (metallic/roughness, GGX). Colours are shaded in
// linear space. A custom shader's code goes between the head and the tail.
const char* kPbrHead = "#version 330 core\n" GS_SHADOW_GLSL GS_LIGHTS_GLSL GS_MASK_GLSL R"(
in vec3 vN; in vec3 vWorld; in vec2 vUvF; in vec2 vUvB; in vec4 vColF; in vec4 vColB; in vec4 vSurf;
out vec4 fragColor;
uniform sampler2D _BaseMap, _NormalMap, _MetallicMap, _RoughnessMap, _OcclusionMap, _HeightMap, _EmissionMap, _OpacityMap;
uniform float _Time;
struct Surface {
    vec3 albedo;     // linear colour
    float metallic;
    float roughness;
    vec3 normal;     // world space, unit length
    vec3 emission;   // linear, added after lighting
    float ao;
    float alpha;
    vec2 uv;
    vec3 worldPos;
    vec3 viewDir;    // towards the viewer
    float layer;     // a layer over the surface: 0 at the bottom .. 1 the top one; a thing on it: how high up
    float part;      // 0 the surface, 1 one of its layers (grass, moss), 2 a thing strewn on it (a rock, a tuft)
    float seed;      // a thing's own random number, 0 .. 1
    float height;    // the surface's height here, 0 .. 1 (its relief: stones' tops high, the cracks low)
};
struct Vertex { vec3 position; vec3 normal; vec2 uv; float pinned; };   // (displace()'s: core/Material.h; it runs per vertex)
)" SURFACE_HELPERS_GLSL;

const char* kPbrTail = R"(
uniform int uHas[7];        // normal metallic roughness occlusion height emission opacity
uniform float uStrength[7];
uniform bool uHasBase; uniform float uBaseStrength; uniform bool uFlipY; uniform vec3 uEmission; uniform bool uBlend;
uniform vec3 uEye; uniform vec3 uForward; uniform bool uPerspective;
uniform vec3 uLight; uniform float uAlpha; uniform float uFade;
uniform bool uSunOn; uniform vec3 uSunColor; uniform vec3 uSkyAmbient; uniform vec3 uGroundAmbient;
uniform vec3 uEnvSky; uniform vec3 uEnvHorizon; uniform vec3 uEnvGround;
uniform float uLayerDensity;  // the built-in grass: strands a texture tile across
uniform bool uRelief;         // the surface is moved by its height (shade its cracks)
uniform bool uCutout;         // holes where alpha is under a half
uniform bool uFoliage;        // shaded as facing up (Z), from either side: baked grass lit as its ground
uniform bool uBakeBlend;      // Bake Materials: drawn over what is there (a painted layer)
uniform int uBakeOut;         // Bake Materials: 0 lit as usual, 1 albedo, 2 normal, 3 roughness metallic occlusion, 4 emission, 5 opacity
const float PI = 3.14159265;
vec3 lin(vec3 c) { return pow(max(c, vec3(0.0)), vec3(2.2)); }
float distributionGGX(float NoH, float a) {
    float a2 = a * a;
    float d = NoH * NoH * (a2 - 1.0) + 1.0;
    return a2 / max(PI * d * d, 1e-6);
}
float visibilitySmith(float NoV, float NoL, float a) {
    float k = a * 0.5;
    return 0.25 / max((NoV * (1.0 - k) + k) * (NoL * (1.0 - k) + k), 1e-4);
}
vec3 gSpecular = vec3(0.0); // what the surface reflects, whatever its opacity
vec3 directLight(vec3 radiance, vec3 L, vec3 N, vec3 V, vec3 albedo, vec3 F0, float metallic, float a) {
    float NoL = max(dot(N, L), 0.0);
    if (NoL <= 0.0) return vec3(0.0);
    vec3 H = normalize(L + V);
    float NoV = max(dot(N, V), 1e-3), NoH = max(dot(N, H), 0.0), VoH = max(dot(V, H), 0.0);
    vec3 F = F0 + (1.0 - F0) * pow(1.0 - VoH, 5.0);
    vec3 spec = F * distributionGGX(NoH, a) * visibilitySmith(NoV, NoL, a);
    // Scaled by PI so that a white surface facing a light of 1 comes out at 1.
    gSpecular += spec * PI * radiance * NoL;
    return albedo * (1.0 - metallic) * (1.0 - F) * radiance * NoL;
}
uniform bool uBakeFront;   // (baking: the side being baked; the page's own winding says nothing)
void main() {
    bool front = uBakeOut > 0 ? uBakeFront : gl_FrontFacing;
    vec2 uv = front ? vUvF : vUvB;
    vec4 vertexColor = front ? vColF : vColB;
    if (vertexColor.a < 0.0) vertexColor.a = 1.0; // the unpainted-back flag
    vertexColor = maskPaint(vertexColor);
    vec3 Ng = normalize(vN);
    if (!front) Ng = -Ng;
    vec3 V = uPerspective ? normalize(uEye - vWorld) : -uForward;

    // Tangent frame from the screen-space derivatives of position and uv.
    vec3 dp1 = dFdx(vWorld), dp2 = dFdy(vWorld);
    vec2 duv1 = dFdx(uv), duv2 = dFdy(uv);
    vec3 dp2p = cross(dp2, Ng), dp1p = cross(Ng, dp1);
    vec3 T = dp2p * duv1.x + dp1p * duv2.x;
    vec3 B = dp2p * duv1.y + dp1p * duv2.y;
    float scale = sqrt(max(dot(T, T), dot(B, B)));
    bool frame = scale > 1e-12;
    if (frame) { T /= scale; B /= scale; }

    // Height: parallax occlusion in the direction of the viewer (not on layers and things, nor while baking).
    if (frame && uHas[4] != 0 && uStrength[4] > 0.0 && vSurf.y < 0.5 && uBakeOut == 0) {
        vec3 tv = vec3(dot(V, T), dot(V, B), dot(V, Ng));
        const int steps = 24;
        float layer = 1.0 / float(steps);
        vec2 delta = tv.xy / max(tv.z, 0.2) * uStrength[4] * 0.05 * layer;
        float depth = 0.0;
        float h = 1.0 - textureGrad(_HeightMap, uv, duv1, duv2).r;
        for (int i = 0; i < steps && depth < h; ++i) {
            uv -= delta;
            depth += layer;
            h = 1.0 - textureGrad(_HeightMap, uv, duv1, duv2).r;
        }
    }

    Surface s;
    s.uv = uv;
    s.worldPos = vWorld;
    s.viewDir = V;
    vec3 base = vertexColor.rgb;
    float baseAlpha = 1.0;
    if (uHasBase) {
        vec4 t = mt_tex(_BaseMap, uv);
        base = mix(base, t.rgb, uBaseStrength);
        if (uBlend || uCutout) baseAlpha = mix(1.0, t.a, uBaseStrength);
    }
    s.albedo = lin(base);
    s.metallic = uStrength[1] * (uHas[1] != 0 ? mt_tex(_MetallicMap, uv).r : 1.0);
    s.roughness = uStrength[2] * (uHas[2] != 0 ? mt_tex(_RoughnessMap, uv).r : 1.0);
    s.normal = Ng;
    if (frame && uHas[0] != 0) {
        vec3 t = mt_tex(_NormalMap, uv).xyz * 2.0 - 1.0;
        if (uFlipY) t.y = -t.y;
        t.xy *= uStrength[0];
        s.normal = normalize(T * t.x + B * t.y + Ng * max(t.z, 1e-3));
    }
    s.emission = lin(uEmission) * uStrength[5];
    if (uHas[5] != 0) s.emission *= lin(mt_tex(_EmissionMap, uv).rgb);
    s.ao = uHas[3] != 0 ? mix(1.0, mt_tex(_OcclusionMap, uv).r, uStrength[3]) : 1.0;
    s.alpha = vertexColor.a * baseAlpha;
    if (uHas[6] != 0) s.alpha *= mix(1.0, mt_tex(_OpacityMap, uv).r, uStrength[6]);
    s.layer = vSurf.x;
    s.part = vSurf.y;
    s.seed = vSurf.z;
    s.height = vSurf.w;
    if (uVary.z > 0.0)   // (colour varied in patches across the surface)
        s.albedo *= mix(1.0 - uVary.z * 0.45, 1.0 + uVary.z * 0.3, srf_noise(uv / max(uVary.w, 1e-3)) * 0.65 + srf_noise(uv / max(uVary.w, 1e-3) * 3.1) * 0.35);
    if (uRelief && s.part < 0.5) s.ao *= mix(0.5, 1.0, smoothstep(0.0, 0.55, s.height));   // (its cracks in shade)
    if (s.part > 1.5) s.albedo *= lin(vColB.rgb);   // (a thing: tinted)
    if (s.part > 0.5 && s.part < 1.5) {
        // a layer: the built-in grass, a strand in each cell of a fine grid, tapering to its own height; where the
        // material is painted thinly, fewer strands. A shader of its own may draw anything else (s.layer, s.alpha).
        vec2 g = uv * uLayerDensity;
        vec2 cell = mod(floor(g), uLayerDensity);
        vec2 f = fract(g) - 0.5 + (srf_hash2(cell + 3.7) - 0.5) * 0.5;
        float top = 0.45 + 0.55 * srf_hash(cell);
        float there = step(srf_hash(cell + 19.19), s.alpha);
        float r = 0.36 * pow(max(1.0 - s.layer / top, 0.0), 0.7) + 0.04;   // (a strand: thick at its root, to a point)
        s.alpha = (s.layer <= top && length(f) < r) ? there : 0.0;
        s.ao *= mix(0.3, 1.0, s.layer);
        s.albedo *= mix(0.8, 1.15, srf_hash(cell + 7.1));
    }

    if (s.part > 2.5) {
        // a grass card: its blades, cut out of it; coloured as the ground where it stands, lighter to the tips, in
        // its own shade at the roots (in place of the ground's occlusion map), lit with the ground's normal
        float shade;
        if (srf_blades(s.height, s.layer, s.seed, shade) < 0.5) discard;
        s.albedo *= shade * mix(0.85, 1.1, s.layer);
        s.albedo = mix(s.albedo, s.albedo * vec3(1.15, 1.08, 0.7), s.layer * s.layer * 0.5);
        s.ao = mix(0.8, 1.0, s.layer);
        s.alpha = 1.0;
        s.normal = normalize(vN);
    }

    surface(s);
    if ((s.part > 0.5 && s.part < 1.5) || uCutout) {   // (layers and cut-outs: whole or not there)
        if (s.alpha < 0.5) discard;
        s.alpha = 1.0;
    }
    if (uFoliage && uBakeOut == 0) s.normal = vec3(0.0, 0.0, 1.0);
    if (uBakeOut > 0) {
        // the material, not the light: what Bake Materials keeps in its pictures. The page is drawn flat (its x and y
        // are the baked texture's u and v), so the normal is put in the frame the baked material will be drawn in.
        float a = clamp(s.alpha, 0.0, 1.0);
        if (uBakeOut == 1) {   // (a layer keeps its shade in its colour: its baked copy has no occlusion map)
            vec3 c = s.part > 0.5 && (s.part < 1.5 || s.part > 2.5) ? s.albedo * s.ao : s.albedo;   // (and a card's)
            fragColor = vec4(pow(clamp(c, 0.0, 1.0), vec3(1.0 / 2.2)), a);
            return;
        }
        if (uBakeOut == 2) {
            vec3 Nb = normalize(s.normal);
            vec3 q1 = dFdx(vWorld), q2 = dFdy(vWorld);
            vec3 c2 = cross(q2, Ng), c1 = cross(Ng, q1);
            vec3 Tb = c2, Bb = c1;   // (the atlas' uv runs with x and y: du = (1, 0), dv = (0, 1) a pixel)
            float sc = sqrt(max(dot(Tb, Tb), dot(Bb, Bb)));
            vec3 t = vec3(0.0, 0.0, 1.0);
            if (sc > 1e-20) {
                Tb /= sc; Bb /= sc;
                float tt = dot(Tb, Tb), tb = dot(Tb, Bb), bb = dot(Bb, Bb), det = tt * bb - tb * tb;
                float nt = dot(Nb, Tb), nb = dot(Nb, Bb);
                t.xy = abs(det) > 1e-12 ? vec2(bb * nt - tb * nb, tt * nb - tb * nt) / det : vec2(0.0);
                t.z = max(dot(Nb, Ng), 0.0);
            }
            fragColor = vec4(clamp(t * 0.5 + 0.5, 0.0, 1.0), a);
            return;
        }
        if (uBakeOut == 3) { fragColor = vec4(clamp(s.roughness, 0.0, 1.0), clamp(s.metallic, 0.0, 1.0), clamp(s.ao, 0.0, 1.0), a); return; }
        if (uBakeOut == 4) { fragColor = vec4(pow(clamp(s.emission, 0.0, 1.0), vec3(1.0 / 2.2)), a); return; }
        // (a painted layer covers what is under it by its weight: blended over it, not put in its place)
        fragColor = uBakeBlend ? vec4(1.0, 1.0, 1.0, a) : vec4(a, a, a, 1.0);
        return;
    }

    vec3 N = normalize(s.normal);
    float metallic = clamp(s.metallic, 0.0, 1.0);
    float roughness = clamp(s.roughness, 0.045, 1.0);
    float a = roughness * roughness;
    vec3 albedo = max(s.albedo, vec3(0.0));
    vec3 F0 = mix(vec3(0.04), albedo, metallic);
    float NoV = max(dot(N, V), 1e-3);

    // The plain shader adds display colours: the light above the ambient keeps
    // the same total at a surface facing it.
    vec3 ambientDisplay = uSunOn ? mix(uGroundAmbient, uSkyAmbient, N.z * 0.5 + 0.5) : vec3(0.6);
    vec3 sunDisplay = uSunOn ? uSunColor : vec3(0.4);
    vec3 ambient = lin(ambientDisplay);
    vec3 sun = lin(ambientDisplay + sunDisplay) - ambient;
    float sh = (uShadows && dot(Ng, uLight) > 0.0) ? shadowAt(vWorld, Ng) : 1.0;
    vec3 color = directLight(sun * sh, uLight, N, V, albedo, F0, metallic, a);
    for (int i = 0; i < uLightCount; ++i) {
        vec3 L;
        vec3 c = lightAt(i, vWorld, L);
        if (dot(c, c) > 1e-8 && dot(Ng, L) > 0.0) c *= lightShadow(i, vWorld, Ng);
        color += directLight(c, L, N, V, albedo, F0, metallic, a);
    }

    // Image based light from the sky gradient (Karis' analytic split-sum fit).
    vec3 R = reflect(-V, N);
    vec3 env = R.z >= 0.0 ? mix(uEnvHorizon, uEnvSky, pow(clamp(R.z, 0.0, 1.0), 0.45))
                          : mix(uEnvHorizon, uEnvGround, clamp(-R.z * 6.0, 0.0, 1.0));
    env = mix(lin(env), ambient, roughness * roughness);
    vec4 r = roughness * vec4(-1.0, -0.0275, -0.572, 0.022) + vec4(1.0, 0.0425, 1.04, -0.04);
    float a004 = min(r.x * r.x, exp(-9.28 * NoV)) * r.x + r.y;
    vec2 ab = vec2(-1.04, 1.04) * a004 + r.zw;
    color += albedo * (1.0 - metallic) * ambient * s.ao + s.emission;
    gSpecular += env * (F0 * ab.x + ab.y) * s.ao;

    // Reflections stay at full strength on glass: they lie on top of the surface.
    float alpha = clamp(s.alpha, 0.0, 1.0);
    float reflected = clamp(max(gSpecular.r, max(gSpecular.g, gSpecular.b)), 0.0, 1.0);
    float outAlpha = alpha + reflected * (1.0 - alpha);
    color = (color * alpha + gSpecular) / max(outAlpha, 1e-3);
    color = pow(clamp(color, 0.0, 1.0), vec3(1.0 / 2.2));
    fragColor = vec4(mix(color, vec3(1.0), uFade), outAlpha * uAlpha);
}
)";

QByteArray pbrFragmentSource(const std::string& user) {
    QByteArray src(kPbrHead);
    if (user.empty()) {
        src += "void surface(inout Surface s) {}\n";
    } else {
        // String 0, so that messages count the lines of the user's code.
        src += "#line 1\n";
        src += QByteArray::fromStdString(user);
        src += "\n";
    }
    src += "#line 1000\n";
    src += kPbrTail;
    return src;
}

const char* kLineVS = R"(#version 330 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec4 aCol;
uniform mat4 uMVP;
out vec4 vCol;
void main() { vCol = aCol; gl_Position = uMVP * vec4(aPos, 1.0); }
)";

// Expands lines into screen-space quads (core profile has no wide lines).
const char* kLineGS = R"(#version 330 core
layout(lines) in;
layout(triangle_strip, max_vertices = 4) out;
in vec4 vCol[];
out vec4 gCol;
// Screen distance along the line for dashes: linear on screen (not
// perspective-corrected), so a long line into the distance keeps an even
// dash pattern instead of smearing into a solid one.
noperspective out float gDist;
uniform vec2 uViewport;
uniform float uWidth;
void main() {
    vec4 p0 = gl_in[0].gl_Position, p1 = gl_in[1].gl_Position;
    // Clip against the near plane (z >= -w); a point behind it would project
    // to huge or mirrored screen coordinates.
    float d0 = p0.z + p0.w, d1 = p1.z + p1.w;
    if (d0 < 0.0 && d1 < 0.0) return;
    bool clip0 = d0 < 0.0, clip1 = d1 < 0.0;
    if (clip0) p0 = mix(p0, p1, d0 / (d0 - d1));
    if (clip1) p1 = mix(p1, p0, d1 / (d1 - d0));
    vec2 s0 = (p0.xy / p0.w) * 0.5 * uViewport;
    vec2 s1 = (p1.xy / p1.w) * 0.5 * uViewport;
    vec2 d = s1 - s0;
    float len = length(d);
    vec2 dir = len > 1e-6 ? d / len : vec2(1.0, 0.0);
    vec2 nrm = vec2(-dir.y, dir.x) * (uWidth * 0.5);
    vec2 ext = dir * (uWidth * 0.25);
    vec2 o0 = (nrm - ext) / (0.5 * uViewport), o1 = (nrm + ext) / (0.5 * uViewport);
    vec2 o0n = (-nrm - ext) / (0.5 * uViewport), o1n = (-nrm + ext) / (0.5 * uViewport);
    // The dash pattern starts at the end that was not clipped, so it stays
    // put while the camera moves.
    float g0 = clip0 ? len : 0.0, g1 = clip0 ? 0.0 : len;
    gCol = vCol[0]; gDist = g0;
    gl_Position = vec4(p0.xy + o0 * p0.w, p0.z, p0.w); EmitVertex();
    gCol = vCol[0]; gDist = g0;
    gl_Position = vec4(p0.xy + o0n * p0.w, p0.z, p0.w); EmitVertex();
    gCol = vCol[1]; gDist = g1;
    gl_Position = vec4(p1.xy + o1 * p1.w, p1.z, p1.w); EmitVertex();
    gCol = vCol[1]; gDist = g1;
    gl_Position = vec4(p1.xy + o1n * p1.w, p1.z, p1.w); EmitVertex();
    EndPrimitive();
}
)";

const char* kLineFS = R"(#version 330 core
in vec4 gCol;
noperspective in float gDist;
uniform int uDash;
uniform float uDpr;
out vec4 fragColor;
void main() {
    if (uDash == 1 && mod(gDist, 10.0 * uDpr) > 6.0 * uDpr) discard;
    if (uDash == 2 && mod(gDist, 6.0 * uDpr) > 2.5 * uDpr) discard;
    fragColor = gCol;
}
)";

const char* kSkyVS = R"(#version 330 core
out vec2 vNdc;
void main() {
    vec2 p = vec2((gl_VertexID == 1) ? 3.0 : -1.0, (gl_VertexID == 2) ? 3.0 : -1.0);
    vNdc = p;
    gl_Position = vec4(p, 0.999999, 1.0);
}
)";

const char* kSkyFS = "#version 330 core\n" GS_SHADOW_GLSL R"(
in vec2 vNdc;
uniform mat4 uInvVP;
uniform vec4 uSky; uniform vec4 uHorizon; uniform vec4 uGround; uniform vec4 uBg;
uniform bool uUseSky; uniform bool uUseGround;
uniform bool uSunOn; uniform vec3 uSunDir; uniform vec3 uSunColor; uniform float uDaylight;
out vec4 fragColor;
void main() {
    vec4 a = uInvVP * vec4(vNdc, -1.0, 1.0);
    vec4 b = uInvVP * vec4(vNdc, 1.0, 1.0);
    vec3 dir = normalize(b.xyz / b.w - a.xyz / a.w);
    if (dir.z >= 0.0) {
        if (!uUseSky) { fragColor = uBg; return; }
        float t = pow(clamp(dir.z, 0.0, 1.0), 0.45);
        fragColor = mix(uHorizon, uSky, t);
    } else {
        if (!uUseGround) { fragColor = uUseSky ? uHorizon : uBg; return; }
        float t = clamp(-dir.z * 6.0, 0.0, 1.0);
        fragColor = mix(mix(uGround, uHorizon, 0.35), uGround, t);
    }
    if (uSunOn) {
        // Night falls with the sun; the sky around it glows, the disc burns out.
        float keep = mix(0.14, 1.0, uDaylight);
        if (uUseSky || uUseGround) fragColor.rgb *= keep;
        float c = dot(dir, uSunDir);
        if (uUseSky && dir.z >= 0.0) {
            // A soft glow around a disc brighter than anything near it.
            float halo = pow(max(c, 0.0), 900.0) * 0.45 + pow(max(c, 0.0), 40.0) * 0.14;
            fragColor.rgb += uSunColor * halo;
            float disc = smoothstep(0.99975, 0.99985, c);
            fragColor.rgb = mix(fragColor.rgb, vec3(1.0, 1.0, 0.97), disc * step(0.001, uSunDir.z + 0.03));
        } else if (uUseGround && dir.z < 0.0) {
            fragColor.rgb *= mix(0.85, 1.05, clamp(uSunDir.z * 1.5, 0.0, 1.0));
        }
    }
    // Shadows cast onto the ground plane (z = 0).
    vec3 o = a.xyz / a.w;
    if (uShadows && dir.z < 0.0 && o.z > 0.0) {
        vec3 g = o + dir * (-o.z / dir.z);
        fragColor.rgb *= 1.0 - 0.35 * (1.0 - shadowAt(g, vec3(0.0, 0.0, 1.0)));
    }
}
)";

const char* kFlatVS = R"(#version 330 core
layout(location=0) in vec3 aPos;
uniform mat4 uMVP;
void main() { gl_Position = uMVP * vec4(aPos, 1.0); }
)";

const char* kFlatFS = R"(#version 330 core
uniform vec4 uColor;
uniform bool uStipple;
out vec4 fragColor;
void main() {
    if (uStipple) {
        ivec2 p = ivec2(gl_FragCoord.xy);
        int row = p.y % 4;
        if (row == 1 || row == 3) discard;
        if (((p.x + (row == 2 ? 2 : 0)) % 4) != 0) discard;
    }
    fragColor = uColor;
}
)";

const char* kDepthVS = R"(#version 330 core
layout(location=0) in vec3 aPos;
uniform mat4 uMVP;
void main() { gl_Position = uMVP * vec4(aPos, 1.0); }
)";

const char* kDepthFS = R"(#version 330 core
void main() {}
)";

// Screen-space ambient occlusion: a full-screen triangle, then the occlusion
// estimated from the depth of the faces, then a depth-aware blur multiplied
// over the shaded faces.
const char* kScreenVS = R"(#version 330 core
out vec2 vUv;
void main() {
    vec2 p = vec2((gl_VertexID == 1) ? 3.0 : -1.0, (gl_VertexID == 2) ? 3.0 : -1.0);
    vUv = p * 0.5 + 0.5;
    gl_Position = vec4(p, 0.0, 1.0);
}
)";

// Light rays (cinematic): light scattered by the air towards the camera,
// marched along each pixel's view ray up to the surface behind it. The sun's
// shafts come from its shadow maps; lamps make beams, blocked by the model
// through ray tracing.
const char* kVolumeFS = "#version 330 core\n" GS_SHADOW_GLSL GS_LIGHTS_GLSL R"(
in vec2 vUv;
uniform sampler2D uDepth;
uniform mat4 uInvVP;
uniform vec3 uEye;
uniform float uDensity;  // scattering per meter (sunlight)
uniform float uLampDensity; // the same for lamps (far dimmer than the sun, so the air shows them more)
uniform float uMaxDist;
uniform bool uSunShafts;
uniform vec3 uSunCol;
uniform int uVolLights;
out vec4 fragColor;
float hg(float c, float g) {
    float g2 = g * g;
    return (1.0 - g2) / (12.566371 * pow(max(1.0 + g2 - 2.0 * g * c, 1e-4), 1.5));
}
void main() {
    float z = texture(uDepth, vUv).r;
    vec4 w = uInvVP * vec4(vUv * 2.0 - 1.0, z * 2.0 - 1.0, 1.0);
    w.xyz /= w.w;
    vec3 rd = w.xyz - uEye;
    float dist = length(rd);
    rd /= max(dist, 1e-6);
    if (z >= 1.0) dist = uMaxDist;
    dist = min(dist, uMaxDist);
    const int STEPS = 32;
    float stepLen = dist / float(STEPS);
    float j = rtNoise();
    float phaseSun = hg(dot(rd, uRtSun), 0.6);
    vec3 acc = vec3(0.0);
    float trans = 1.0;
    for (int i = 0; i < STEPS; ++i) {
        vec3 p = uEye + rd * ((float(i) + j) * stepLen);
        vec3 L = vec3(0.0), lamps = vec3(0.0);
        if (uSunShafts) L += uSunCol * shadowMapHard(p) * phaseSun;
        for (int k = 0; k < uLightCount && k < uVolLights; ++k) {
            int type = int(uLightParam[k].x + 0.5);
            if (type == 2 && !uRtOn) continue; // an even haze otherwise
            vec3 Ld;
            vec3 c = lightAt(k, p, Ld);
            if (dot(c, c) < 1e-8) continue;
            float vis = 1.0;
            if (uRtOn && k < uRtLights) {
                float dl = type == 2 ? 1e7 : length(uLightPos[k] - p) - uRtEps;
                vis = rtOccluded(p, Ld, dl) ? 0.0 : 1.0;
            }
            lamps += c * vis * hg(dot(rd, Ld), 0.3);
        }
        acc += trans * (L * uDensity + lamps * uLampDensity) * stepLen;
        trans *= exp(-uDensity * stepLen);
    }
    fragColor = vec4(acc, 1.0);
}
)";


#define GS_VIEWPOS_GLSL R"(
uniform sampler2D uDepth;
uniform mat4 uInvProj;
vec3 viewPos(vec2 uv) {
    float d = texture(uDepth, uv).r;
    vec4 p = uInvProj * vec4(uv * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);
    return p.xyz / p.w;
}
)"

const char* kAoFS = "#version 330 core\n" GS_VIEWPOS_GLSL R"(
in vec2 vUv;
uniform mat4 uProj;
uniform float uRadius;
uniform vec2 uTexel;
out vec4 fragColor;
const int K = 16;
void main() {
    if (texture(uDepth, vUv).r >= 1.0) { fragColor = vec4(1.0); return; }
    vec3 P = viewPos(vUv);
    // Normal from the neighbour on the flatter side (keeps silhouettes clean).
    vec3 px = viewPos(vUv + vec2(uTexel.x, 0.0)) - P, nx = P - viewPos(vUv - vec2(uTexel.x, 0.0));
    vec3 py = viewPos(vUv + vec2(0.0, uTexel.y)) - P, ny = P - viewPos(vUv - vec2(0.0, uTexel.y));
    vec3 N = normalize(cross(abs(px.z) < abs(nx.z) ? px : nx, abs(py.z) < abs(ny.z) ? py : ny));
    vec3 toEye = length(P) > 0.0 && uProj[3][3] < 0.5 ? -P : vec3(0.0, 0.0, 1.0);
    if (dot(N, toEye) < 0.0) N = -N;
    vec3 T = normalize(cross(N, abs(N.z) < 0.9 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0)));
    vec3 B = cross(N, T);
    // A 4x4 pixel pattern rotates the samples; the blur pass averages it out.
    ivec2 ip = ivec2(gl_FragCoord.xy) % 4;
    float rnd = float(ip.x * 4 + ip.y) / 16.0;
    float occ = 0.0;
    for (int i = 0; i < K; ++i) {
        float fi = (float(i) + 0.5) / float(K);
        float a = float(i) * 2.39996323 + rnd * 6.2831853;
        float r = sqrt(fi);
        vec3 dir = T * (cos(a) * r) + B * (sin(a) * r) + N * sqrt(max(1.0 - fi, 0.05));
        float s = mix(0.15, 1.0, fract(fi + rnd) * fract(fi + rnd));
        vec3 S = P + dir * (uRadius * s);
        vec4 c = uProj * vec4(S, 1.0);
        vec2 uv = c.xy / c.w * 0.5 + 0.5;
        if (uv.x < 0.0 || uv.y < 0.0 || uv.x > 1.0 || uv.y > 1.0) continue;
        if (texture(uDepth, uv).r >= 1.0) continue;
        float sceneZ = viewPos(uv).z;
        float range = smoothstep(0.0, 1.0, uRadius / max(abs(P.z - sceneZ), 1e-6));
        occ += (sceneZ >= S.z + uRadius * 0.03 ? 1.0 : 0.0) * range;
    }
    fragColor = vec4(vec3(1.0 - occ / float(K)), 1.0);
}
)";

const char* kAoBlendFS = "#version 330 core\n" GS_VIEWPOS_GLSL R"(
in vec2 vUv;
uniform sampler2D uAo;
uniform vec2 uTexel;
uniform float uStrength;
out vec4 fragColor;
void main() {
    if (texture(uDepth, vUv).r >= 1.0) { fragColor = vec4(1.0); return; }
    float z0 = viewPos(vUv).z;
    float sum = 0.0, wsum = 0.0;
    for (int y = -2; y <= 1; ++y)
        for (int x = -2; x <= 1; ++x) {
            vec2 uv = vUv + vec2(float(x) + 0.5, float(y) + 0.5) * uTexel;
            float dz = abs(viewPos(uv).z - z0) / max(abs(z0), 1e-3);
            float w = 1.0 / (1.0 + dz * 200.0);
            sum += texture(uAo, uv).r * w;
            wsum += w;
        }
    float ao = sum / max(wsum, 1e-6);
    fragColor = vec4(vec3(mix(1.0, ao, uStrength)), 1.0);
}
)";

constexpr int kShadowSize = 4096;
constexpr int kNearShadowSize = 4096;
constexpr int kNearUnit = 14; // and 15: the near shadow map (compare and raw depth)
constexpr int kRtUnit = 11;   // 11..13: the ray tracing buffers (3..10 are a material's maps)
const Vec3 kLightDir = Vec3(-0.3, -0.6, 0.75).normalized(); // the plain modelling light

// Uniform locations by program and name (the names are string literals, so
// their addresses are stable). Looking a location up by name asks the driver
// each time; the faces of every instance set some thirty uniforms per frame.
// Forgotten whenever a program is linked or freed (a new one could take the
// old one's address).
std::map<std::pair<const QOpenGLShaderProgram*, const char*>, int>& ulocCache() {
    static std::map<std::pair<const QOpenGLShaderProgram*, const char*>, int> c;
    return c;
}
int uloc(QOpenGLShaderProgram* p, const char* name) {
    auto& c = ulocCache();
    const auto key = std::make_pair((const QOpenGLShaderProgram*)p, name);
    auto it = c.find(key);
    if (it != c.end()) return it->second;
    const int l = p->uniformLocation(name);
    c.emplace(key, l);
    return l;
}
void forgetUniformLocations() { ulocCache().clear(); }

void setColor(QOpenGLShaderProgram* p, const char* name, const Color& c) { p->setUniformValue(uloc(p, name), c.r, c.g, c.b, c.a); }

void setMat(QOpenGLShaderProgram* p, const char* name, const Mat4& m) {
    float f[16];
    m.toFloat(f);
    p->setUniformValue(uloc(p, name), QMatrix4x4(f).transposed());
}

constexpr int kFaceStride = 22; // floats per face vertex (position, normal, uv front, uv back, colour front, back, surface)
// a painted layer's vertex over a face's mask: a face vertex, then where it is on its mask page, the channel of its
// material there, the channels below it (x < 0: the colour layer)
constexpr int kMaskStride = kFaceStride + 14;
// (pages and their index as core/PaintMask.h lays them out: kMaskPageCells, kMaskCell, kMaskPageSize, kMaskIndexWidth)
static_assert(kMaskTile == 64 && kMaskPageSize == 2112, "the shaders' mask constants");

} // namespace

Color Renderer::axisColor(int axis) {
    switch (axis) {
    case 0: return Color::rgb8(230, 0, 0);
    case 1: return Color::rgb8(0, 170, 0);
    default: return Color::rgb8(0, 0, 230);
    }
}

Renderer::Renderer() = default;
Renderer::~Renderer() = default;

bool Renderer::initialize(QString* log) {
    if (!initializeOpenGLFunctions()) {
        if (log) *log = "OpenGL 3.3 core functions unavailable";
        return false;
    }
    auto make = [&](std::unique_ptr<QOpenGLShaderProgram>& prog, const char* vs, const char* gs, const char* fs) {
        prog = std::make_unique<QOpenGLShaderProgram>();
        bool ok = prog->addShaderFromSourceCode(QOpenGLShader::Vertex, vs);
        if (gs) ok = ok && prog->addShaderFromSourceCode(QOpenGLShader::Geometry, gs);
        ok = ok && prog->addShaderFromSourceCode(QOpenGLShader::Fragment, fs);
        ok = ok && prog->link();
        forgetUniformLocations();
        if (!ok && log) *log += prog->log() + "\n";
        return ok;
    };
    bool ok = make(faceProg_, kFaceVS, nullptr, kFaceFS);
    ok = make(lineProg_, kLineVS, kLineGS, kLineFS) && ok;
    ok = make(skyProg_, kSkyVS, nullptr, kSkyFS) && ok;
    ok = make(flatProg_, kFlatVS, nullptr, kFlatFS) && ok;
    ok = make(depthProg_, kDepthVS, nullptr, kDepthFS) && ok;
    ok = make(aoProg_, kScreenVS, nullptr, kAoFS) && ok;
    ok = make(aoBlendProg_, kScreenVS, nullptr, kAoBlendFS) && ok;
    ok = make(volumeProg_, kScreenVS, nullptr, kVolumeFS) && ok;
    const QByteArray pbrFs = pbrFragmentSource({});
    ok = make(pbrProg_, kFaceVS, nullptr, pbrFs.constData()) && ok;
    if (!ok) return false;
    clock_.start();

    glGenTextures(1, &shadowTex_);
    glBindTexture(GL_TEXTURE_2D, shadowTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, kShadowSize, kShadowSize, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glBindTexture(GL_TEXTURE_2D, 0);
    glGenBuffers(3, rtTbo_);
    glGenTextures(3, rtTex_);
    for (int k = 0; k < 3; ++k) {
        static const float zero[8] = {};
        glBindBuffer(GL_TEXTURE_BUFFER, rtTbo_[k]);
        glBufferData(GL_TEXTURE_BUFFER, sizeof(zero), zero, GL_DYNAMIC_DRAW);
        glBindTexture(GL_TEXTURE_BUFFER, rtTex_[k]);
        glTexBuffer(GL_TEXTURE_BUFFER, GL_RGBA32F, rtTbo_[k]);
    }
    glBindBuffer(GL_TEXTURE_BUFFER, 0);
    glBindTexture(GL_TEXTURE_BUFFER, 0);
    glGenSamplers(1, &rawSampler_);
    glSamplerParameteri(rawSampler_, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glSamplerParameteri(rawSampler_, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glSamplerParameteri(rawSampler_, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(rawSampler_, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(rawSampler_, GL_TEXTURE_COMPARE_MODE, GL_NONE);
    glGenFramebuffers(1, &shadowFbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, shadowTex_, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    bool fboOk = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!fboOk) {
        if (log) *log += "shadow framebuffer incomplete\n";
        return false;
    }

    glGenVertexArrays(1, &dynVao_);
    glGenBuffers(1, &dynVbo_);
    glBindVertexArray(dynVao_);
    glBindBuffer(GL_ARRAY_BUFFER, dynVbo_);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 7 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 7 * sizeof(float), (void*)(3 * sizeof(float)));

    glGenVertexArrays(1, &flatVao_);
    glGenBuffers(1, &flatVbo_);
    glBindVertexArray(flatVao_);
    glBindBuffer(GL_ARRAY_BUFFER, flatVbo_);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void*)0);

    glGenVertexArrays(1, &skyVao_);
    glBindVertexArray(0);
    initialized_ = true;
    return true;
}

void Renderer::cleanup() {
    if (!initialized_) return;
    for (auto& [id, t] : textures_) glDeleteTextures(1, &t.id);
    textures_.clear();
    freeMesh(top_);
    for (auto& [d, g] : defs_) freeMesh(g);
    defs_.clear();
    glDeleteBuffers(1, &dynVbo_);
    glDeleteBuffers(1, &flatVbo_);
    glDeleteVertexArrays(1, &dynVao_);
    glDeleteVertexArrays(1, &flatVao_);
    glDeleteVertexArrays(1, &skyVao_);
    if (nearFbo_) glDeleteFramebuffers(1, &nearFbo_);
    if (nearTex_) glDeleteTextures(1, &nearTex_);
    nearFbo_ = nearTex_ = 0;
    if (rawSampler_) glDeleteSamplers(1, &rawSampler_);
    glDeleteTextures(3, rtTex_);
    glDeleteBuffers(3, rtTbo_);
    for (int k = 0; k < 3; ++k) rtTex_[k] = rtTbo_[k] = 0;
    rtUploadedRev_ = 0;
    rayScene_ = RayScene();
    rawSampler_ = 0;
    glDeleteFramebuffers(1, &shadowFbo_);
    glDeleteTextures(1, &shadowTex_);
    shadowFbo_ = shadowTex_ = 0;
    freeAoTargets();
    forgetUniformLocations();
    surfaceProgs_.clear();
    displaceDepthProgs_.clear();
    frameDoc_ = nullptr;
    surfaceLogs_.clear();
    surfaceProps_.clear();
    pbrProg_.reset();
    aoProg_.reset();
    aoBlendProg_.reset();
    depthProg_.reset();
    faceProg_.reset();
    lineProg_.reset();
    skyProg_.reset();
    flatProg_.reset();
    initialized_ = false;
}

unsigned Renderer::textureFor(Id mat, int slot) const {
    auto it = textures_.find({mat, slot});
    return it == textures_.end() ? 0 : it->second.id;
}

void Renderer::syncTextures(const Document& doc) {
    const auto& mats = doc.state.materials;
    auto texOf = [&](Id m, int slot) -> const Texture& { return slot < 0 ? mats[m].texture : mats[m].maps[slot].tex; };
    // Drop textures of removed/changed materials.
    for (auto it = textures_.begin(); it != textures_.end();) {
        const auto [m, slot] = it->first;
        bool keep = m < (Id)mats.size() && texOf(m, slot).valid() && texOf(m, slot).revision == it->second.revision;
        if (!keep) {
            glDeleteTextures(1, &it->second.id);
            it = textures_.erase(it);
        } else {
            ++it;
        }
    }
    for (Id m = 0; m < (Id)mats.size(); ++m)
        for (int slot = -1; slot < MapSlotCount; ++slot) {
            const Texture& tex = texOf(m, slot);
            if (!tex.valid() || textures_.count({m, slot})) continue;
            QImage img = decodeTexture(tex);
            if (img.isNull()) continue;
            // Limit size for GPU memory; keep power-of-two friendly mipmapping.
            if (img.width() > 4096 || img.height() > 4096)
                img = img.scaled(4096, 4096, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            img = img.convertToFormat(QImage::Format_RGBA8888);
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
            img = img.flipped(Qt::Vertical);
#else
            img = img.mirrored(false, true);
#endif
            GpuTex t;
            t.revision = tex.revision;
            glGenTextures(1, &t.id);
            glBindTexture(GL_TEXTURE_2D, t.id);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, img.width(), img.height(), 0, GL_RGBA, GL_UNSIGNED_BYTE, img.constBits());
            glGenerateMipmap(GL_TEXTURE_2D);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
            textures_[{m, slot}] = t;
        }
    glBindTexture(GL_TEXTURE_2D, 0);
}

void Renderer::invalidate() {
    top_.revision = 0;
    for (auto& [d, g] : defs_) g.revision = 0;
    builtMatRevision_ = 0;
}

bool Renderer::compileSurfaceShader(const std::string& source, QString* log) {
    if (!initialized_) {
        if (log) *log = QStringLiteral("The renderer is not ready.");
        return false;
    }
    auto it = surfaceProgs_.find(source);
    if (it == surfaceProgs_.end()) {
        auto prog = std::make_unique<QOpenGLShaderProgram>();
        const QByteArray fs = pbrFragmentSource(source);
        const std::string vs = shaderDisplaces(source) ? displaceVertexSource(source) : std::string(kFaceVS);
        bool ok = prog->addShaderFromSourceCode(QOpenGLShader::Vertex, vs.c_str());
        ok = ok && prog->addShaderFromSourceCode(QOpenGLShader::Fragment, fs.constData());
        ok = ok && prog->link();
        forgetUniformLocations();
        if (!ok) {
            surfaceLogs_[source] = prog->log().trimmed();
            prog.reset();
        }
        it = surfaceProgs_.emplace(source, std::move(prog)).first;
    }
    if (log) *log = it->second ? QString() : surfaceLogs_[source];
    return it->second != nullptr;
}

QOpenGLShaderProgram* Renderer::displaceDepthProgram(const Material& m) {
    if (!m.customShader() || !shaderDisplaces(m.shader) || !compileSurfaceShader(m.shader)) return nullptr;
    auto it = displaceDepthProgs_.find(m.shader);
    if (it == displaceDepthProgs_.end()) {
        auto prog = std::make_unique<QOpenGLShaderProgram>();
        const std::string vs = displaceVertexSource(m.shader);
        bool ok = prog->addShaderFromSourceCode(QOpenGLShader::Vertex, vs.c_str());
        ok = ok && prog->addShaderFromSourceCode(QOpenGLShader::Fragment, kDepthFS);
        ok = ok && prog->link();
        forgetUniformLocations();
        if (!ok) prog.reset();
        it = displaceDepthProgs_.emplace(m.shader, std::move(prog)).first;
    }
    return it->second.get();
}

void Renderer::drawBatchDepth(const Batch& b, const Mat4& vp, const Mat4& xf) {
    // (a shader that moves the surface casts its shadow moved too, when shaders show)
    const Material* m = frameDoc_ && frameDoc_->style.showShaders() && b.advFront ? frameDoc_->material(b.matFront) : nullptr;
    QOpenGLShaderProgram* p = m ? displaceDepthProgram(*m) : nullptr;
    if (!p) {
        depthProg_->bind();
        setMat(depthProg_.get(), "uMVP", vp * xf);
        glDrawArrays(GL_TRIANGLES, b.first, b.count);
        return;
    }
    p->bind();
    setMat(p, "uModel", xf);
    setMat(p, "uViewProj", vp);
    {
        Mat4 inv = xf.inverted();
        float n[9];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) n[r * 3 + c] = (float)inv.at(c, r);
        p->setUniformValue(uloc(p, "uNrm"), QMatrix3x3(n));
    }
    p->setUniformValue(uloc(p, "uBake"), false);
    setShaderProps(p, *m, b.matFront, true);
    glDrawArrays(GL_TRIANGLES, b.first, b.count);
}

QOpenGLShaderProgram* Renderer::surfaceProgram(const Material& m) {
    if (!m.customShader()) return pbrProg_.get();
    // A shader that does not compile falls back to the standard look.
    return compileSurfaceShader(m.shader) ? surfaceProgs_[m.shader].get() : pbrProg_.get();
}

const HeightImage* Renderer::heightImage(const Document& doc, Id mat) {
    const Material* m = doc.material(mat);
    if (!m || !m->hasMap(MapHeight)) return nullptr;
    const Texture& t = m->maps[MapHeight].tex;
    auto& slot = heights_[mat];
    if (slot.second && slot.first == t.revision) return slot.second.get();
    QImage img = decodeTexture(t);
    if (img.isNull()) return nullptr;
    if (img.width() > 1024 || img.height() > 1024) img = img.scaled(1024, 1024, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    img = img.convertToFormat(QImage::Format_Grayscale8);
    auto h = std::make_shared<HeightImage>();
    h->w = img.width();
    h->h = img.height();
    h->v.resize(size_t(h->w) * h->h);
    for (int y = 0; y < h->h; ++y) {   // (rows from the bottom, as the GPU has them)
        const uchar* row = img.constScanLine(h->h - 1 - y);
        for (int x = 0; x < h->w; ++x) h->v[size_t(y) * h->w + x] = row[x] / 255.0f;
    }
    slot = {t.revision, h};
    return h.get();
}

void Renderer::freeMesh(MeshGpu& g) {
    for (MeshChunk& c : g.chunks) {
        if (c.vbo) glDeleteBuffers(1, &c.vbo);
        if (c.vao) glDeleteVertexArrays(1, &c.vao);
        if (c.maskVbo) glDeleteBuffers(1, &c.maskVbo);
        if (c.maskVao) glDeleteVertexArrays(1, &c.maskVao);
    }
    freeMaskPages(g);
    g = MeshGpu();
}

void Renderer::freeMaskPages(MeshGpu& g) {
    for (MeshGpu::MaskPage& p : g.maskPages) {
        if (p.cover) glDeleteTextures(1, &p.cover);
        if (p.color) glDeleteTextures(1, &p.color);
    }
    g.maskPages.clear();
    g.maskSlots.clear();
    g.maskCells = 0;
    if (g.maskIndex) glDeleteTextures(1, &g.maskIndex);
    g.maskIndex = 0;
    g.maskIndexRows = 0;
    g.maskIndexData.clear();
    g.maskRegions.clear();
    g.maskFree.clear();
    g.maskIndexDirtyFrom = g.maskIndexDirtyTo = -1;
}

// A run of the index for a face's tiles on a page (cleared): one given back that fits, else past the end.
Renderer::MeshGpu::MaskRegion Renderer::maskRegion(MeshGpu& g, Id f, int size) {
    MeshGpu::MaskRegion r;
    r.size = size;
    auto fit = std::find_if(g.maskFree.begin(), g.maskFree.end(), [&](const MeshGpu::MaskRegion& q) { return q.size >= size; });
    if (fit != g.maskFree.end()) {
        r.base = fit->base;
        if (fit->size == size) g.maskFree.erase(fit);
        else fit->base += size, fit->size -= size;
    } else {
        r.base = (int)(g.maskIndexData.size() / 4);
        g.maskIndexData.resize(g.maskIndexData.size() + size_t(size) * 4);
    }
    std::fill(g.maskIndexData.begin() + size_t(r.base) * 4, g.maskIndexData.begin() + size_t(r.base + size) * 4, 0);
    const int from = r.base / kMaskIndexWidth, to = (r.base + size - 1) / kMaskIndexWidth;
    g.maskIndexDirtyFrom = g.maskIndexDirtyFrom < 0 ? from : std::min(g.maskIndexDirtyFrom, from);
    g.maskIndexDirtyTo = std::max(g.maskIndexDirtyTo, to);
    g.maskRegions[f].push_back(r);
    return r;
}

void Renderer::freeMaskRegions(MeshGpu& g, Id f) {
    auto it = g.maskRegions.find(f);
    if (it == g.maskRegions.end()) return;
    for (const MeshGpu::MaskRegion& r : it->second) g.maskFree.push_back(r);
    g.maskRegions.erase(it);
}

void Renderer::sendMaskIndex(MeshGpu& g) {
    if (g.maskIndexDirtyFrom < 0) return;
    const int rows = (int)((g.maskIndexData.size() / 4 + kMaskIndexWidth - 1) / kMaskIndexWidth);
    g.maskIndexData.resize(size_t(rows) * kMaskIndexWidth * 4);   // (whole rows)
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (!g.maskIndex || rows > g.maskIndexRows) {   // (made again, larger, with all of it)
        if (!g.maskIndex) glGenTextures(1, &g.maskIndex);
        glBindTexture(GL_TEXTURE_2D, g.maskIndex);
        g.maskIndexRows = std::max(rows, std::max(1, g.maskIndexRows * 2));
        std::vector<uint8_t> all(size_t(g.maskIndexRows) * kMaskIndexWidth * 4, 0);
        std::copy(g.maskIndexData.begin(), g.maskIndexData.end(), all.begin());
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kMaskIndexWidth, g.maskIndexRows, 0, GL_RGBA, GL_UNSIGNED_BYTE, all.data());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    } else {
        glBindTexture(GL_TEXTURE_2D, g.maskIndex);
        const int from = g.maskIndexDirtyFrom, to = std::min(g.maskIndexDirtyTo, rows - 1);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, from, kMaskIndexWidth, to - from + 1, GL_RGBA, GL_UNSIGNED_BYTE,
                        g.maskIndexData.data() + size_t(from) * kMaskIndexWidth * 4);
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_2D, 0);
    g.maskIndexDirtyFrom = g.maskIndexDirtyTo = -1;
}

int Renderer::maskSlot(MeshGpu& g, Id f, const FaceMask& mask, const MaskTileKey& key) {
    // what it shows: its tile and the edges of its neighbours
    uint64_t want = 1469598103934665603ull;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            auto it = mask.tiles.find({key.first + dx, key.second + dy});
            want = (want ^ (it == mask.tiles.end() ? 0 : it->second->revision)) * 1099511628211ull;
        }
    auto [it, fresh] = g.maskSlots.try_emplace({f, key.first, key.second});
    MeshGpu::MaskSlot& slot = it->second;
    if (fresh) slot.cell = g.maskCells++;
    else if (slot.key == want) return slot.cell;
    slot.key = want;
    const int page = slot.cell / (kMaskPageCells * kMaskPageCells), at = slot.cell % (kMaskPageCells * kMaskPageCells);
    while ((int)g.maskPages.size() <= page) {
        MeshGpu::MaskPage pg;
        for (unsigned* t : {&pg.cover, &pg.color}) {
            glGenTextures(1, t);
            glBindTexture(GL_TEXTURE_2D, *t);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kMaskPageSize, kMaskPageSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            // (no mipmaps: they would blur tiles into their neighbours on the page)
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
        g.maskPages.push_back(pg);
    }
    std::vector<uint8_t> px(size_t(kMaskCell) * kMaskCell * 4);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (const bool cover : {true, false}) {
        maskTileWithBorder(mask, key, cover, px.data());
        glBindTexture(GL_TEXTURE_2D, cover ? g.maskPages[page].cover : g.maskPages[page].color);
        glTexSubImage2D(GL_TEXTURE_2D, 0, (at % kMaskPageCells) * kMaskCell, (at / kMaskPageCells) * kMaskCell, kMaskCell, kMaskCell, GL_RGBA,
                        GL_UNSIGNED_BYTE, px.data());
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_2D, 0);
    return slot.cell;
}

namespace {
// The box of the local changes that took the mesh from revision `from` to the one it has; false if it was changed
// otherwise too (it is built again whole).
bool localChangeSince(const Mesh& m, uint64_t from, std::pair<Vec3, Vec3>& box) {
    const auto& log = m.localChanges();
    bool any = false;
    for (size_t guard = 0; from != m.revision && guard <= log.size(); ++guard) {
        auto it = std::find_if(log.rbegin(), log.rend(), [&](const Mesh::LocalChange& c) { return c.from == from; });
        if (it == log.rend()) return false;
        if (!any) box = {it->mn, it->mx};
        for (int k = 0; k < 3; ++k) {
            box.first[k] = std::min(box.first[k], it->mn[k]);
            box.second[k] = std::max(box.second[k], it->mx[k]);
        }
        any = true;
        from = it->to;
    }
    return from == m.revision && any;
}
} // namespace

Renderer::MeshGpu& Renderer::meshGpu(const Document& doc, Id def) {
    MeshGpu& g = def == kNone ? top_ : defs_[def];
    const Mesh& m = def == kNone ? doc.state.mesh : doc.state.defs[def].mesh;
    const uint64_t hk = heatKey(doc, def);
    if (g.revision != m.revision || g.matRevision != doc.materialsRevision || g.heatKey != hk) {
        std::pair<Vec3, Vec3> box;
        const bool local = g.matRevision == doc.materialsRevision && g.heatKey == hk && !g.chunks.empty() &&
                           m.faces.size() >= g.faceChunk.size() && localChangeSince(m, g.revision, box);
        buildMesh(g, m, doc, def, local ? &box : nullptr);
        g.heatKey = hk;
        m.bounds(g.bmin, g.bmax, g.bany);
        g.revision = m.revision;
        g.matRevision = doc.materialsRevision;
    }
    return g;
}

bool Renderer::outsideView(const MeshGpu& g, const Mat4& xf, const Mat4& viewProj) const {
    if (!g.bany) return true;
    return outsideBox(g.bmin, g.bmax, viewProj * xf);
}

bool Renderer::outsideBox(const Vec3& mn, const Vec3& mx, const Mat4& m) {
    // Outside when all eight corners are beyond the same clip plane.
    int out[6] = {};
    for (int i = 0; i < 8; ++i) {
        const Vec3 c((i & 1) ? mx.x : mn.x, (i & 2) ? mx.y : mn.y, (i & 4) ? mx.z : mn.z);
        double w;
        const Vec3 p = m.transformPoint(c, &w);
        // transformPoint divides by w: undo it for the clip-space test.
        const double x = p.x * w, y = p.y * w, z = p.z * w;
        out[0] += x < -w;
        out[1] += x > w;
        out[2] += y < -w;
        out[3] += y > w;
        out[4] += z < -w;
        out[5] += z > w;
    }
    for (int k = 0; k < 6; ++k)
        if (out[k] == 8) return true;
    return false;
}

uint64_t Renderer::heatKey(const Document& doc, Id def) const {
    if (doc.style.faceStyle != RenderStyle::BoneWeights) return 0;
    uint64_t k = 0x9E3779B97F4A7C15ull ^ (uint64_t(int64_t(heatBone_) + 2) * 1000003ull);
    const Skeleton& sk = doc.state.activeSkeleton();
    if (def == doc.state.activeDef()) {   // (the mesh being edited: its vertices weighted by the bones of its level)
        for (const VertexWeights& w : sk.weights) {
            k = k * 1315423911ull ^ uint64_t(uint32_t(w.vertex));
            for (int i = 0; i < 4; ++i) {
                uint32_t bits;
                std::memcpy(&bits, &w.weight[i], 4);
                k = k * 31 ^ (uint64_t(uint32_t(w.bone[i])) << 32 | bits);
            }
        }
    } else {
        for (const BoneBinding& b : sk.bindings)
            if (b.instance >= 0 && b.instance < (Id)doc.state.instances.size() && doc.state.instances[b.instance].def == def)
                k = k * 131 ^ (uint64_t(uint32_t(b.bone)) + 7);
    }
    return k | 1;
}

namespace {
// the heat map's colour of a weight (0..1): blue, cyan, green, yellow, red
Color heatColor(float w) {
    static const float stops[5][3] = {{0.10f, 0.14f, 0.55f}, {0.10f, 0.60f, 0.95f}, {0.20f, 0.82f, 0.28f}, {0.98f, 0.86f, 0.12f}, {0.92f, 0.14f, 0.10f}};
    w = std::clamp(w, 0.0f, 1.0f) * 4;
    const int i = std::min(3, int(w));
    const float t = w - float(i);
    Color c;
    c.r = stops[i][0] + (stops[i + 1][0] - stops[i][0]) * t;
    c.g = stops[i][1] + (stops[i + 1][1] - stops[i][1]) * t;
    c.b = stops[i][2] + (stops[i + 1][2] - stops[i][2]) * t;
    c.a = 1;
    return c;
}
} // namespace

void Renderer::buildMesh(MeshGpu& g, const Mesh& m, const Document& doc, Id def, const std::pair<Vec3, Vec3>* changed) {
    const RenderStyle& st = doc.style;
    // the bone weight heat map: each vertex of the loose geometry by its weight of the bone, a component's
    // geometry whole (1 when an instance of it is bound to the bone)
    const bool heat = st.faceStyle == RenderStyle::BoneWeights;
    std::unordered_map<Id, float> heatOf;
    float defHeat = -1;
    if (heat) {
        const Skeleton& sk = doc.state.activeSkeleton();
        if (def == doc.state.activeDef()) {
            for (const VertexWeights& w : sk.weights)
                for (int i = 0; i < 4; ++i)
                    if (w.bone[i] == heatBone_ && heatBone_ != kNone) heatOf[w.vertex] = w.weight[i];
        } else {
            defHeat = 0;
            for (const BoneBinding& b : sk.bindings)
                if (b.bone == heatBone_ && heatBone_ != kNone && b.instance >= 0 && b.instance < (Id)doc.state.instances.size() &&
                    doc.state.instances[b.instance].def == def)
                    defHeat = 1;
        }
    }
    // ---- which chunks to build: all of them, or those a local change touched (and those new faces went to)
    auto cellKey = [&](Id f) -> uint64_t {
        if (g.cell <= 0) return 0;
        const Face& F = m.faces[f];
        Vec3 c;
        for (Id v : F.outer) c += m.pos(v);
        c = c / double(std::max<size_t>(F.outer.size(), 1));
        auto q = [&](double x) { return uint64_t(int64_t(std::floor(x / g.cell)) & 0x1FFFFF); };
        return q(c.x) << 42 | q(c.y) << 21 | q(c.z);
    };
    std::vector<char> dirty;
    auto place = [&](Id f) {
        const uint64_t k = cellKey(f);
        auto [it, fresh] = g.cellChunk.try_emplace(k, (int)g.chunks.size());
        if (fresh) g.chunks.emplace_back();
        g.faceChunk[f] = it->second;
        g.chunks[it->second].faces.push_back(f);
        dirty.resize(g.chunks.size(), 0);
        dirty[it->second] = 1;
    };
    if (!changed) {
        for (MeshChunk& c : g.chunks) {
            if (c.vbo) glDeleteBuffers(1, &c.vbo);
            if (c.vao) glDeleteVertexArrays(1, &c.vao);
            if (c.maskVbo) glDeleteBuffers(1, &c.maskVbo);
            if (c.maskVao) glDeleteVertexArrays(1, &c.maskVao);
        }
        g.chunks.clear();
        freeMaskPages(g);
        g.cellChunk.clear();
        // about kChunkFaces faces a chunk, in cells over the mesh's two longest sides
        constexpr size_t kChunkFaces = 2048;
        size_t alive = 0;
        for (const Face& F : m.faces) alive += F.alive;
        g.cell = 0;
        if (alive > 2 * kChunkFaces) {
            Vec3 mn, mx;
            bool any = false;
            m.bounds(mn, mx, any);
            double d[3] = {mx.x - mn.x, mx.y - mn.y, mx.z - mn.z};
            std::sort(d, d + 3, std::greater<double>());
            const double n = double(alive) / kChunkFaces;
            g.cell = any ? std::max({std::sqrt(d[0] * d[1] / n), d[0] / n, 1e-3}) : 0;
        }
        g.faceChunk.assign(m.faces.size(), -1);
        for (Id f = 0; f < (Id)m.faces.size(); ++f)
            if (m.faces[f].alive) place(f);
        dirty.assign(g.chunks.size(), 1);
        g.faceTris.assign(m.faces.size(), {});
    } else {
        dirty.assign(g.chunks.size(), 0);
        const Vec3 mn = changed->first, mx = changed->second;
        for (size_t i = 0; i < g.chunks.size(); ++i) {
            const MeshChunk& c = g.chunks[i];
            if (c.fany && c.fmin.x <= mx.x && c.fmin.y <= mx.y && c.fmin.z <= mx.z && c.fmax.x >= mn.x && c.fmax.y >= mn.y &&
                c.fmax.z >= mn.z)
                dirty[i] = 1;
        }
        const Id was = (Id)g.faceChunk.size();
        g.faceChunk.resize(m.faces.size(), -1);
        for (Id f = was; f < (Id)m.faces.size(); ++f)
            if (m.faces[f].alive) place(f);
        g.faceTris.resize(m.faces.size());
    }

    // ---- shared by the chunks built
    const bool makesSurface = !heat && materialsMakeSurface(doc.state.materials);
    bool relief = false;   // (relief is cut across a chunk's border: it is given its neighbours too)
    if (makesSurface)
        for (const Material& mm : doc.state.materials) relief = relief || mm.surface.hasRelief() || shaderDisplaceDetail(mm) > 0;
    size_t totalFaces = 0;
    for (const MeshChunk& c : g.chunks) totalFaces += c.faces.size();
    using PaintList = std::vector<std::pair<int, float>>;
    std::vector<PaintList> paintOf(m.vertices.size());
    std::vector<std::vector<std::array<Id, 3>>> faceTriIds(m.faces.size());
    auto key = vertexFaceKey;

    struct Entry {
        std::vector<float> data;
        Batch b;
    };
    auto colorOf = [&](Id mat, bool front) {
        const Material* mm = doc.material(mat);
        if (!mm) return front ? st.frontColor : st.backColor;
        Color c = mm->color;
        c.a = mm->opacity;
        return c;
    };
    auto put = [](std::vector<float>& d, const Vec3& p, const Vec3& n, const Vec2& uf, const Vec2& ub, const Color& cf, const Color& cb,
                  float layer, float part, float seed, float height) {
        const float vals[kFaceStride] = {(float)p.x, (float)p.y, (float)p.z, (float)n.x, (float)n.y, (float)n.z,
                                         (float)uf.x, (float)uf.y, (float)ub.x, (float)ub.y,
                                         cf.r, cf.g, cf.b, cf.a, cb.r, cb.g, cb.b, cb.a, layer, part, seed, height};
        d.insert(d.end(), vals, vals + kFaceStride);
    };
    // Layers are composited over each other in material id order, so a vertex's normalised weights turn into
    // "over" opacities.
    auto alphaAt = [](const PaintList& P, Id L) {
        double rest = 1;
        for (const auto& [mat, w] : P) rest -= w;
        double cum = std::max(rest, 0.0);
        for (Id mat = -1;;) {
            Id next = std::numeric_limits<Id>::max();   // next material id above `mat` present at this vertex
            float wn = 0;
            for (const auto& [pm, w] : P)
                if (pm > mat && pm < next) next = pm, wn = w;
            if (next == std::numeric_limits<Id>::max()) return 0.0f;
            cum += wn;
            if (next == L) return cum > 1e-9 ? (float)(wn / cum) : 0.0f;
            mat = next;
        }
    };

    struct Corner {
        Vec3 p, rest, n;   // drawn here; its texture taken at rest (on the face, before its relief moved it)
        const PaintList* paint;
        Id vid;            // (kNone: made by the relief)
        float height;
        float pinned = 0;  // (a cut vertex a shader's displace() must leave: aSurf's seed)
    };
    auto growBox = [](Vec3& mn, Vec3& mx, const Vec3& p) {
        mn = Vec3(std::min(mn.x, p.x), std::min(mn.y, p.y), std::min(mn.z, p.z));
        mx = Vec3(std::max(mx.x, p.x), std::max(mx.y, p.y), std::max(mx.z, p.z));
    };
    const double big = std::numeric_limits<double>::infinity();
    // first each chunk built: its faces still there (its overlay triangles are made again), and their corners' box
    for (int ci = 0; ci < (int)g.chunks.size(); ++ci) {
        if (!dirty[ci]) continue;
        MeshChunk& ch = g.chunks[ci];
        std::erase_if(ch.faces, [&](Id f) {
            g.faceTris[f].clear();
            return !m.faces[f].alive || g.faceChunk[f] != ci;
        });
        ch.fmin = Vec3(big, big, big);
        ch.fmax = Vec3(-big, -big, -big);
        ch.fany = false;
        for (Id f : ch.faces) {
            const Face& F = m.faces[f];
            for (Id v : F.outer) growBox(ch.fmin, ch.fmax, m.pos(v)), ch.fany = true;
            for (const auto& h : F.holes)
                for (Id v : h) growBox(ch.fmin, ch.fmax, m.pos(v));
        }
    }
    std::vector<char> corner(m.vertices.size(), 0);
    std::vector<Corner> cs;
    for (int ci = 0; ci < (int)g.chunks.size(); ++ci) {
        if (!dirty[ci]) continue;
        MeshChunk& ch = g.chunks[ci];
        if (!ch.fany) {
            ch.batches.clear();
            ch.bany = false;
            continue;
        }
        for (Id f : ch.faces) faceTriIds[f] = faceTriangles(m, f);
        // the faces that may share a corner with it: those of the chunks whose boxes meet its own
        std::vector<Id> around;
        for (const MeshChunk& o : g.chunks)
            if (o.fany && o.fmin.x <= ch.fmax.x && o.fmin.y <= ch.fmax.y && o.fmin.z <= ch.fmax.z && o.fmax.x >= ch.fmin.x &&
                o.fmax.y >= ch.fmin.y && o.fmax.z >= ch.fmin.z)
                around.insert(around.end(), o.faces.begin(), o.faces.end());
        const std::unordered_map<uint64_t, Vec3> smoothN = smoothVertexNormals(m, ch.faces, around);
        for (Id f : ch.faces)
            for (const auto& t : faceTriIds[f])
                for (Id vid : t) {
                    paintOf[vid].clear();
                    for (const PaintWeight& w : m.vertices[vid].paint) paintOf[vid].push_back({w.material, w.weight});
                }
        SurfaceOut surf;
        if (makesSurface) {
            std::vector<Id> faces = ch.faces;
            if (relief && g.chunks.size() > 1) {   // (and the faces across its border: those sharing a corner with it)
                for (Id f : ch.faces)
                    for (Id v : m.faces[f].outer) corner[v] = 1;
                for (Id h : around) {
                    if (g.faceChunk[h] == ci || !m.faces[h].alive) continue;
                    for (Id v : m.faces[h].outer)
                        if (corner[v]) {
                            faces.push_back(h);
                            faceTriIds[h] = faceTriangles(m, h);
                            break;
                        }
                }
                for (Id f : ch.faces)
                    for (Id v : m.faces[f].outer) corner[v] = 0;
            }
            // (the limits shared out by the faces: a chunk with more of them may make more)
            SurfaceLimits lim;
            if (g.chunks.size() > 1 && totalFaces > 0) {
                const double share = std::clamp(4.0 * double(ch.faces.size()) / double(totalFaces), 1.0 / 32, 1.0);
                lim.maxReliefTris = size_t(lim.maxReliefTris * share);
                lim.maxThings = size_t(lim.maxThings * share);
                lim.maxPieceTris = size_t(lim.maxPieceTris * share);
                lim.maxCards = size_t(lim.maxCards * share);
            }
            generateMeshSurface(m, doc.state.materials, faces, faceTriIds, smoothN, [&](Id mat) { return heightImage(doc, mat); }, surf, lim);
            for (size_t i = ch.faces.size(); i < faces.size(); ++i) faceTriIds[faces[i]].clear();
        }

        std::map<std::tuple<int, int, int>, Entry> groups;
        std::map<Id, Entry> paintGroups;   // per painted material, drawn in id order
        std::map<Id, Entry> shellGroups, thingGroups, cardGroups;   // the surfaces' layers, things and grass cards, per material
        for (Id f : ch.faces) {
            const Face& F = m.faces[f];
            if (!F.alive || F.hidden || faceTriIds[f].empty()) continue;

            const Material* mf = heat ? nullptr : doc.material(F.front.material);
            const Material* mb = heat ? nullptr : doc.material(F.back.material);
            bool texF = mf && mf->hasTexture();
            bool texB = mb && mb->hasTexture();
            const bool advF = mf && mf->advanced(), advB = mb && mb->advanced();
            Color cf = colorOf(F.front.material, true), cb = colorOf(F.back.material, false);
            if (heat) cf = cb = heatColor(defHeat >= 0 ? defHeat : 0);
            bool transparent = !heat && (cf.a < 0.999f || cb.a < 0.999f || (mf && mf->blended()) || (mb && mb->blended()));
            // Nothing painted on the back: the face shader dots it (negative alpha flags it).
            if (!mb) cb.a = -1.0f;
            const bool keyF = texF || advF, keyB = texB || advB;
            auto gk = std::make_tuple(keyF ? F.front.material : -1, keyB ? F.back.material : -1, transparent ? 1 : 0);
            Entry& en = groups[gk];
            en.b.matFront = keyF ? F.front.material : kNone;
            en.b.matBack = keyB ? F.back.material : kNone;
            en.b.texFront = texF;
            en.b.texBack = texB;
            en.b.advFront = advF;
            en.b.advBack = advB;
            en.b.transparent = transparent;
            en.b.cutout = (mf && mf->cutout) || (mb && mb->cutout);

            cs.clear();
            if (auto rit = surf.faceTris.find(f); rit != surf.faceTris.end()) {
                for (const auto& t : rit->second)
                    for (uint32_t k : t) {
                        const SurfaceVertex& sv = surf.verts[k];
                        cs.push_back({sv.p, sv.rest, sv.n, &surf.paint[k], kNone, sv.height, sv.seed});
                    }
            } else {
                for (const auto& t : faceTriIds[f])
                    for (Id vid : t) {
                        Vec3 n = F.normal;
                        if (auto it = smoothN.find(key(vid, f)); it != smoothN.end()) n = it->second;
                        cs.push_back({m.pos(vid), m.pos(vid), n, &paintOf[vid], vid, 0.5f});
                    }
            }
            auto& ft = g.faceTris[f];
            ft.clear();
            for (const Corner& c : cs) {
                const Vec2 uf = faceTexCoord(F, true, c.rest, mf), ub = faceTexCoord(F, false, c.rest, mb);
                if (heat && defHeat < 0) {   // (each vertex its own weight)
                    auto hw = heatOf.find(c.vid);
                    cf = cb = heatColor(hw != heatOf.end() ? hw->second : 0.0f);
                }
                put(en.data, c.p, c.n, uf, ub, cf, cb, 0, 0, c.pinned, c.height);
                ft.push_back((float)c.p.x);
                ft.push_back((float)c.p.y);
                ft.push_back((float)c.p.z);
            }

            // Painted textures: one blended layer per material over this face.
            std::vector<Id> layers;
            for (const Corner& c : cs)
                for (const auto& [pm, w] : *c.paint)
                    if (std::find(layers.begin(), layers.end(), pm) == layers.end() && !(doc.material(pm) && doc.material(pm)->surfaceOnly))
                        layers.push_back(pm);   // (a surface-only material: what its surface makes, never a colour over the face)
            for (Id L : layers) {
                const Material* ml = doc.material(L);
                const bool tex = ml && ml->hasTexture();
                Color c = colorOf(L, true);
                Entry& pe = paintGroups[L];
                const bool adv = ml && ml->advanced();
                pe.b.matFront = pe.b.matBack = (tex || adv) ? L : kNone;
                pe.b.texFront = pe.b.texBack = tex;
                pe.b.advFront = pe.b.advBack = adv;
                pe.b.paint = true;
                for (size_t t = 0; t + 2 < cs.size(); t += 3) {
                    float a[3];
                    for (int i = 0; i < 3; ++i) a[i] = alphaAt(*cs[t + i].paint, L);
                    if (a[0] <= 0 && a[1] <= 0 && a[2] <= 0) continue;
                    for (int i = 0; i < 3; ++i) {
                        const Corner& k = cs[t + i];
                        const Vec2 uf = projectedTexCoord(F, true, k.rest, ml), ub = projectedTexCoord(F, false, k.rest, ml);
                        Color ca = c;
                        ca.a = c.a * a[i];
                        put(pe.data, k.p, k.n, uf, ub, ca, ca, 0, 0, 0, k.height);
                    }
                }
            }
        }

        // the surfaces' layers (alpha tested, over the ground) and things (solid)
        for (const SurfacePiece& pc : surf.pieces) {
            if (g.faceChunk[pc.face] != ci) continue;   // (a neighbour's, given for its relief)
            const Face& F = m.faces[pc.face];
            const Material* mat = doc.material(pc.material);
            const Color c = colorOf(pc.material, true);
            const bool layer = pc.kind == SurfacePiece::Layers;
            Entry& e = (layer ? shellGroups : pc.cards ? cardGroups : thingGroups)[pc.material];
            e.b.matFront = e.b.matBack = pc.material;
            e.b.texFront = e.b.texBack = mat && mat->hasTexture();
            e.b.advFront = e.b.advBack = mat && mat->advanced();
            e.b.shell = layer || pc.cards;
            e.b.oneSided = true;
            e.b.bothSides = pc.cards;
            const Color tint(pc.tint.r, pc.tint.g, pc.tint.b);
            for (const SurfaceVertex& v : pc.tris) {
                const Vec2 uv = pc.painted ? projectedTexCoord(F, pc.front, v.rest, mat) : faceTexCoord(F, pc.front, v.rest, mat);
                Color ca = c;
                ca.a = c.a * v.cover;
                Color shown = layer ? ca : Color(c.r * tint.r, c.g * tint.g, c.b * tint.b, c.a);
                put(e.data, v.p, v.n, uv, uv, shown, layer ? ca : tint, v.layer, v.part, v.seed, v.height);
            }
        }

        // ---- the Texture Brush's paint over the faces' masks (core/PaintMask.h): a layer for each material on a
        // mask, then the colour painted over them, drawn over the pieces of the face on its painted tiles
        std::map<std::pair<Id, int>, Entry> maskGroups;   // (material, page): drawn in material id order
        std::map<int, Entry> colourGroups;                // by page
        for (Id f : ch.faces) freeMaskRegions(g, f);   // (made again, as it is now)
        if (!heat)
            for (Id f : ch.faces) {
                const Face& F = m.faces[f];
                if (!F.mask || F.mask->tiles.empty() || F.hidden || faceTriIds[f].empty()) continue;
                const FaceMask& mk = *F.mask;
                // its tiles' cells, and on each page they are on the box of them there: its index, its region
                struct OnPage {
                    int x0 = INT_MAX, y0 = INT_MAX, x1 = INT_MIN, y1 = INT_MIN;
                    bool has[kMaskSlots] = {}, colour = false;
                    std::vector<std::pair<MaskTileKey, int>> cells;
                };
                std::map<int, OnPage> pages;
                for (const auto& [key, tile] : mk.tiles) {
                    const int cell = maskSlot(g, f, mk, key);
                    OnPage& op = pages[cell / (kMaskPageCells * kMaskPageCells)];
                    op.x0 = std::min(op.x0, key.first), op.x1 = std::max(op.x1, key.first);
                    op.y0 = std::min(op.y0, key.second), op.y1 = std::max(op.y1, key.second);
                    op.cells.push_back({key, cell % (kMaskPageCells * kMaskPageCells)});
                    for (size_t i = 0; i < tile->cover.size(); i += 4) {
                        for (int k = 0; k < kMaskSlots; ++k) op.has[k] = op.has[k] || tile->cover[i + k];
                        op.colour = op.colour || tile->color[i + 3];
                    }
                }
                auto normalAt = [&](Id vid) {   // (smooth across soft edges, as the face itself is drawn)
                    auto it = smoothN.find(key(vid, f));
                    return it != smoothN.end() ? it->second : F.normal;
                };
                for (auto& [page, op] : pages) {
                    const int w = op.x1 - op.x0 + 1, h = op.y1 - op.y0 + 1;
                    const MeshGpu::MaskRegion r = maskRegion(g, f, w * h);
                    for (const auto& [key, at] : op.cells) {
                        uint8_t* e = g.maskIndexData.data() + size_t(r.base + (key.second - op.y0) * w + (key.first - op.x0)) * 4;
                        e[0] = (uint8_t)(at % kMaskPageCells), e[1] = (uint8_t)(at / kMaskPageCells), e[3] = 255;
                    }
                    const float region[4] = {(float)r.base, (float)w, (float)h, 0};
                    // the face's own triangles: its texels from the corner of its tiles' box here
                    auto putLayer = [&](std::vector<float>& d, const Material* ml, const Color& c, const float* sel, const float* below) {
                        for (const auto& T : faceTriIds[f])
                            for (int i = 0; i < 3; ++i) {
                                const Vec3 p = m.pos(T[i]);
                                put(d, p, normalAt(T[i]), projectedTexCoord(F, true, p, ml), projectedTexCoord(F, false, p, ml), c, c, 0, 0, 0, 0.5f);
                                const Vec2 t = mk.texel(p);
                                const float extra[14] = {float(t.x - double(op.x0) * kMaskTile), float(t.y - double(op.y0) * kMaskTile),
                                                         sel[0], sel[1], sel[2], sel[3], below[0], below[1], below[2], below[3],
                                                         region[0], region[1], region[2], region[3]};
                                d.insert(d.end(), extra, extra + 14);
                            }
                    };
                    for (int k = 0; k < kMaskSlots; ++k) {
                        const Id L = mk.mats[k];
                        if (L < 0 || !op.has[k]) continue;
                        const Material* ml = doc.material(L);
                        Entry& e = maskGroups[{L, page}];
                        const bool tex = ml && ml->hasTexture(), adv = ml && ml->advanced();
                        e.b.matFront = e.b.matBack = (tex || adv) ? L : kNone;
                        e.b.texFront = e.b.texBack = tex;
                        e.b.advFront = e.b.advBack = adv;
                        e.b.paint = e.b.mask = true;
                        e.b.maskPage = page;
                        float sel[4] = {0, 0, 0, 0}, below[4] = {0, 0, 0, 0};
                        sel[k] = 1;
                        for (int j = 0; j < kMaskSlots; ++j) below[j] = mk.mats[j] >= 0 && mk.mats[j] <= L ? 1.0f : 0.0f;
                        putLayer(e.data, ml, colorOf(L, true), sel, below);
                    }
                    if (op.colour) {
                        Entry& e = colourGroups[page];
                        e.b.paint = e.b.mask = e.b.maskColour = true;
                        e.b.maskPage = page;
                        const float sel[4] = {0, 0, 0, 0}, below[4] = {-1, 0, 0, 0};
                        putLayer(e.data, nullptr, Color(1, 1, 1, 1), sel, below);
                    }
                }
            }

        std::vector<float> all;
        ch.batches.clear();
        auto pushBatch = [&](Entry& en, int phase) {
            en.b.first = (int)(all.size() / kFaceStride);
            en.b.count = (int)(en.data.size() / kFaceStride);
            en.b.phase = phase;
            all.insert(all.end(), en.data.begin(), en.data.end());
            ch.batches.push_back(en.b);
        };
        // Opaque first (with the things on the surfaces), the surfaces' layers, painted layers over them, transparent last.
        for (auto& [k, en] : groups)
            if (!en.b.transparent && !en.data.empty()) pushBatch(en, 0);
        for (auto& [mat, en] : thingGroups)
            if (!en.data.empty()) pushBatch(en, 1);
        for (auto& [mat, en] : cardGroups)
            if (!en.data.empty()) pushBatch(en, 2);
        for (auto& [mat, en] : shellGroups)
            if (!en.data.empty()) pushBatch(en, 3);
        for (auto& [mat, en] : paintGroups)
            if (!en.data.empty()) pushBatch(en, 4);
        for (auto& [k, en] : groups)
            if (en.b.transparent && !en.data.empty()) pushBatch(en, 5);

        // the box of all it draws (for the view)
        ch.bmin = Vec3(big, big, big);
        ch.bmax = Vec3(-big, -big, -big);
        ch.bany = false;
        for (size_t i = 0; i + kFaceStride <= all.size(); i += kFaceStride)
            growBox(ch.bmin, ch.bmax, Vec3(all[i], all[i + 1], all[i + 2])), ch.bany = true;

        if (!ch.vao) {
            glGenVertexArrays(1, &ch.vao);
            glGenBuffers(1, &ch.vbo);
            glBindVertexArray(ch.vao);
            glBindBuffer(GL_ARRAY_BUFFER, ch.vbo);
            const int stride = kFaceStride * sizeof(float);
            glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void*)0);
            glEnableVertexAttribArray(1); glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, (void*)(3 * sizeof(float)));
            glEnableVertexAttribArray(2); glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, (void*)(6 * sizeof(float)));
            glEnableVertexAttribArray(3); glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, stride, (void*)(8 * sizeof(float)));
            glEnableVertexAttribArray(4); glVertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, stride, (void*)(10 * sizeof(float)));
            glEnableVertexAttribArray(5); glVertexAttribPointer(5, 4, GL_FLOAT, GL_FALSE, stride, (void*)(14 * sizeof(float)));
            glEnableVertexAttribArray(6); glVertexAttribPointer(6, 4, GL_FLOAT, GL_FALSE, stride, (void*)(18 * sizeof(float)));
            glBindVertexArray(0);
        }
        glBindBuffer(GL_ARRAY_BUFFER, ch.vbo);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(all.size() * sizeof(float)), all.empty() ? nullptr : all.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);

        // the masks' layers: their own vertices (kMaskStride), over the painted layers above
        std::vector<float> maskAll;
        auto pushMask = [&](Entry& en) {
            en.b.first = (int)(maskAll.size() / kMaskStride);
            en.b.count = (int)(en.data.size() / kMaskStride);
            en.b.phase = 4;
            maskAll.insert(maskAll.end(), en.data.begin(), en.data.end());
            ch.batches.push_back(en.b);
        };
        for (auto& [k, en] : maskGroups) pushMask(en);
        for (auto& [k, en] : colourGroups) pushMask(en);
        if (!maskAll.empty() || ch.maskVbo) {
            if (!ch.maskVao) {
                glGenVertexArrays(1, &ch.maskVao);
                glGenBuffers(1, &ch.maskVbo);
                glBindVertexArray(ch.maskVao);
                glBindBuffer(GL_ARRAY_BUFFER, ch.maskVbo);
                const int stride = kMaskStride * sizeof(float);
                const int sizes[12] = {3, 3, 2, 2, 4, 4, 4, 0, 2, 4, 4, 4};   // (7, aAtlas: only baking's)
                int off = 0;
                for (int a = 0; a < 12; ++a) {
                    if (!sizes[a]) continue;
                    glEnableVertexAttribArray(a);
                    glVertexAttribPointer(a, sizes[a], GL_FLOAT, GL_FALSE, stride, (void*)(intptr_t)(off * sizeof(float)));
                    off += sizes[a];
                }
                glBindVertexArray(0);
            }
            glBindBuffer(GL_ARRAY_BUFFER, ch.maskVbo);
            glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(maskAll.size() * sizeof(float)), maskAll.empty() ? nullptr : maskAll.data(), GL_STATIC_DRAW);
            glBindBuffer(GL_ARRAY_BUFFER, 0);
        }

        // (what was made for its faces is not needed again)
        for (Id f : ch.faces) {
            faceTriIds[f].clear();
            faceTriIds[f].shrink_to_fit();
        }
    }
    sendMaskIndex(g);
}

void Renderer::pushLine(std::vector<float>& d, const Vec3& a, const Vec3& b, const Color& c) {
    float v[14] = {(float)a.x, (float)a.y, (float)a.z, c.r, c.g, c.b, c.a,
                   (float)b.x, (float)b.y, (float)b.z, c.r, c.g, c.b, c.a};
    d.insert(d.end(), v, v + 14);
}

void Renderer::drawLines(const std::vector<float>& data, const Camera& cam, float width, Dash dash, double dpr) {
    if (data.empty()) return;
    lineProg_->bind();
    setMat(lineProg_.get(), "uMVP", cam.viewProjection());
    lineProg_->setUniformValue(uloc(lineProg_.get(), "uViewport"), QVector2D((float)vpW_, (float)vpH_));
    lineProg_->setUniformValue(uloc(lineProg_.get(), "uWidth"), (float)(width * dpr));
    lineProg_->setUniformValue(uloc(lineProg_.get(), "uDash"), (int)dash);
    lineProg_->setUniformValue(uloc(lineProg_.get(), "uDpr"), (float)dpr);
    glBindVertexArray(dynVao_);
    glBindBuffer(GL_ARRAY_BUFFER, dynVbo_);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(data.size() * sizeof(float)), data.data(), GL_STREAM_DRAW);
    glDrawArrays(GL_LINES, 0, (GLsizei)(data.size() / 7));
    glBindVertexArray(0);
}

void Renderer::drawOverlayFaces(const std::vector<float>& tris, const Camera& cam, const Color& c, bool stipple) {
    if (tris.empty()) return;
    flatProg_->bind();
    setMat(flatProg_.get(), "uMVP", cam.viewProjection());
    setColor(flatProg_.get(), "uColor", c);
    flatProg_->setUniformValue(uloc(flatProg_.get(), "uStipple"), stipple);
    glBindVertexArray(flatVao_);
    glBindBuffer(GL_ARRAY_BUFFER, flatVbo_);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(tris.size() * sizeof(float)), tris.data(), GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)(tris.size() / 3));
    glBindVertexArray(0);
}

void Renderer::drawBackground(const Document& doc, const Camera& cam) {
    const RenderStyle& st = doc.style;
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    skyProg_->bind();
    setMat(skyProg_.get(), "uInvVP", cam.viewProjection().inverted());
    setColor(skyProg_.get(), "uSky", st.skyColor);
    setColor(skyProg_.get(), "uHorizon", st.horizonColor);
    setColor(skyProg_.get(), "uGround", st.groundColor);
    setColor(skyProg_.get(), "uBg", st.background);
    skyProg_->setUniformValue(uloc(skyProg_.get(), "uUseSky"), st.sky);
    skyProg_->setUniformValue(uloc(skyProg_.get(), "uUseGround"), st.ground);
    skyProg_->setUniformValue(uloc(skyProg_.get(), "uSunOn"), sunOn_);
    skyProg_->setUniformValue(uloc(skyProg_.get(), "uSunDir"), QVector3D((float)lightDir_.x, (float)lightDir_.y, (float)lightDir_.z));
    skyProg_->setUniformValue(uloc(skyProg_.get(), "uSunColor"), QVector3D((float)sunColor_.x, (float)sunColor_.y, (float)sunColor_.z));
    skyProg_->setUniformValue(uloc(skyProg_.get(), "uDaylight"), (float)daylight_);
    setShadowUniforms(skyProg_.get());
    glBindVertexArray(skyVao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
}

void Renderer::drawMeshFaces(const MeshGpu& g, const Document& doc, const Camera& cam, const Mat4& model, float fade) {
    const RenderStyle& st = doc.style;
    if (st.faceStyle == RenderStyle::Wireframe || g.chunks.empty()) return;
    // The materials' colours, images and surface shaders each show or not
    // (Styles toolbar); hidden line and the bone weight heat map ignore them.
    int mode = 0;   // (the heat map's colours, shaded)
    if (st.faceStyle == RenderStyle::HiddenLine) mode = 2;
    else if (st.materialFaces() && !st.showColors()) mode = 3;
    const bool images = st.showTextures(), shaders = st.showShaders();
    faceProg_->bind();
    setMat(faceProg_.get(), "uMVP", cam.viewProjection() * model);
    setMat(faceProg_.get(), "uModel", model);
    setShadowUniforms(faceProg_.get());
    setLightUniforms(faceProg_.get());
    {
        // Normal matrix: inverse-transpose of the linear part.
        Mat4 inv = model.inverted();
        float n[9];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) n[r * 3 + c] = (float)inv.at(c, r); // row-major
        faceProg_->setUniformValue(uloc(faceProg_.get(), "uNrm"), QMatrix3x3(n));
    }
    faceProg_->setUniformValue(uloc(faceProg_.get(), "uFade"), fade > 0 ? 0.55f : 0.0f);
    faceProg_->setUniformValue(uloc(faceProg_.get(), "uMode"), mode);
    setColor(faceProg_.get(), "uBg", st.background);
    setColor(faceProg_.get(), "uMonoF", Color::rgb8(255, 255, 255));
    setColor(faceProg_.get(), "uMonoB", st.backColor);
    const Vec3& L = lightDir_;
    faceProg_->setUniformValue(uloc(faceProg_.get(), "uLight"), QVector3D((float)L.x, (float)L.y, (float)L.z));
    faceProg_->setUniformValue(uloc(faceProg_.get(), "uSunOn"), sunOn_);
    faceProg_->setUniformValue(uloc(faceProg_.get(), "uSunColor"), QVector3D((float)sunColor_.x, (float)sunColor_.y, (float)sunColor_.z));
    faceProg_->setUniformValue(uloc(faceProg_.get(), "uSkyAmbient"), QVector3D((float)skyAmbient_.x, (float)skyAmbient_.y, (float)skyAmbient_.z));
    faceProg_->setUniformValue(uloc(faceProg_.get(), "uGroundAmbient"), QVector3D((float)groundAmbient_.x, (float)groundAmbient_.y, (float)groundAmbient_.z));
    faceProg_->setUniformValue(uloc(faceProg_.get(), "uSamF"), 0);
    faceProg_->setUniformValue(uloc(faceProg_.get(), "uSamB"), 1);
    faceProg_->setUniformValue(uloc(faceProg_.get(), "uMaskTex"), 3);
    faceProg_->setUniformValue(uloc(faceProg_.get(), "uMaskIndex"), 4);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.0f, 1.0f);
    // A mirroring transform flips the triangle winding.
    const bool mirrored = model.det3() < 0;
    if (mirrored) glFrontFace(GL_CW);
    const bool cull = culling_ && fade <= 0;
    if (cull) glEnable(GL_CULL_FACE);
    const bool xray = st.xray;
    // Each phase over every chunk in view before the next (transparent things last of all).
    const Mat4 mvp = cam.viewProjection() * model;
    std::vector<char> inView(g.chunks.size(), 1);
    if (g.chunks.size() > 1)
        for (size_t i = 0; i < g.chunks.size(); ++i) inView[i] = g.chunks[i].bany && !outsideBox(g.chunks[i].bmin, g.chunks[i].bmax, mvp);
    for (int phase = 0; phase < kPhases; ++phase) {
        for (size_t ci = 0; ci < g.chunks.size(); ++ci) {
            const MeshChunk& chunk = g.chunks[ci];
            if (!inView[ci]) continue;
            int bound = -1;   // (0 its faces' vertices, 1 its masks')
            for (const Batch& b : chunk.batches) {
                if (b.phase != phase) continue;
                // Paint layers only show in the shaded styles, the surfaces' layers only with textures.
                if (b.paint && (mode == 2 || mode == 3)) continue;
                if (bound != (int)b.mask) {
                    glBindVertexArray(b.mask ? chunk.maskVao : chunk.vao);
                    bound = (int)b.mask;
                }
                // a mask's layer: its page (the materials' channels, or the colour) and the index of its tiles, on
                // units 3 and 4 (unused by faceProg_)
                curMaskTex_ = curMaskIndex_ = 0;
                if (b.mask && b.maskPage >= 0 && b.maskPage < (int)g.maskPages.size() && g.maskIndex) {
                    curMaskTex_ = b.maskColour ? g.maskPages[b.maskPage].color : g.maskPages[b.maskPage].cover;
                    curMaskIndex_ = g.maskIndex;
                }
                faceProg_->setUniformValue(uloc(faceProg_.get(), "uMask"), curMaskTex_ != 0);
                glActiveTexture(GL_TEXTURE3);
                glBindTexture(GL_TEXTURE_2D, curMaskTex_);
                glActiveTexture(GL_TEXTURE4);
                glBindTexture(GL_TEXTURE_2D, curMaskIndex_);
                if (b.shell && !images) continue;
                bool transparent = b.transparent || b.paint || xray || fade > 0;
                if (transparent) {
                    glEnable(GL_BLEND);
                    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA); // the framebuffer itself stays opaque
                    glDepthMask(GL_FALSE);
                }
                const float alpha = (xray ? 0.5f : 1.0f) * (fade > 0 ? fade : 1.0f);
                const Material* advF = shaders && b.advFront ? doc.material(b.matFront) : nullptr;
                const Material* advB = shaders && b.advBack ? doc.material(b.matBack) : nullptr;
                if (advF || advB) {
                    // Each side on its own: the PBR renderer works one material at a time.
                    for (const bool front : {false, true}) { // far side first, for what is see-through
                        if (!front && (cull || b.oneSided)) continue;
                        if (b.bothSides) glDisable(GL_CULL_FACE);
                        else glEnable(GL_CULL_FACE);
                        glCullFace(front ? GL_BACK : GL_FRONT);
                        if (const Material* adv = front ? advF : advB) {
                            drawSurfaceSide(b, *adv, front ? b.matFront : b.matBack, cam, st, model, fade, alpha);
                            continue;
                        }
                        faceProg_->bind();
                        faceProg_->setUniformValue(uloc(faceProg_.get(), "uAlpha"), alpha);
                        faceProg_->setUniformValue(uloc(faceProg_.get(), "uTexF"), front && b.texFront && images);
                        faceProg_->setUniformValue(uloc(faceProg_.get(), "uTexB"), !front && b.texBack && images);
                        glActiveTexture(GL_TEXTURE0);
                        glBindTexture(GL_TEXTURE_2D, b.texFront ? textureFor(b.matFront) : 0);
                        glActiveTexture(GL_TEXTURE1);
                        glBindTexture(GL_TEXTURE_2D, b.texBack ? textureFor(b.matBack) : 0);
                        glDrawArrays(GL_TRIANGLES, b.first, b.count);
                    }
                    glCullFace(GL_BACK);
                    if (!cull) glDisable(GL_CULL_FACE);
                    faceProg_->bind();
                    if (transparent) {
                        glDisable(GL_BLEND);
                        glDepthMask(GL_TRUE);
                    }
                    continue;
                }
                faceProg_->setUniformValue(uloc(faceProg_.get(), "uAlpha"), alpha);
                faceProg_->setUniformValue(uloc(faceProg_.get(), "uTexF"), b.texFront && images);
                faceProg_->setUniformValue(uloc(faceProg_.get(), "uTexB"), b.texBack && images);
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, b.texFront ? textureFor(b.matFront) : 0);
                glActiveTexture(GL_TEXTURE1);
                glBindTexture(GL_TEXTURE_2D, b.texBack ? textureFor(b.matBack) : 0);
                glDrawArrays(GL_TRIANGLES, b.first, b.count);
                if (transparent) {
                    glDisable(GL_BLEND);
                    glDepthMask(GL_TRUE);
                }
            }
        }
    }
    if (curMaskTex_) {
        curMaskTex_ = curMaskIndex_ = 0;
        faceProg_->bind();
        faceProg_->setUniformValue(uloc(faceProg_.get(), "uMask"), false);
    }
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindVertexArray(0);
    glDisable(GL_POLYGON_OFFSET_FILL);
    if (cull) glDisable(GL_CULL_FACE);
    if (mirrored) glFrontFace(GL_CCW);
}

// A custom shader's own uniforms: _Time, its properties (as set, else their default()); for a depth pass also its
// maps (displace() may read them), on the units drawSurfaceSide gives them.
void Renderer::setShaderProps(QOpenGLShaderProgram* p, const Material& mat, Id matId, bool bindMaps) {
    if (const int timeLoc = p->uniformLocation("_Time"); timeLoc >= 0) { // only when the shader really reads it
        p->setUniformValue(timeLoc, (float)(clock_.elapsed() * 0.001));
        animated_ = true;
    }
    if (bindMaps) {
        static const char* const kSamplers[MapSlotCount] = {"_NormalMap", "_MetallicMap", "_RoughnessMap", "_OcclusionMap",
                                                            "_HeightMap", "_EmissionMap", "_OpacityMap"};
        p->setUniformValue(uloc(p, "_BaseMap"), 3);
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, textureFor(matId));
        for (int i = 0; i < MapSlotCount; ++i) {
            p->setUniformValue(kSamplers[i], 4 + i);
            glActiveTexture(GL_TEXTURE4 + i);
            glBindTexture(GL_TEXTURE_2D, textureFor(matId, i));
        }
        glActiveTexture(GL_TEXTURE0);
    }
    if (!mat.customShader()) return;
    auto cached = surfaceProps_.find(mat.shader);
    if (cached == surfaceProps_.end()) cached = surfaceProps_.emplace(mat.shader, parseShaderProps(mat.shader)).first;
    for (const ShaderProp& sp : cached->second) {
        auto it = mat.shaderProps.find(sp.name);
        const std::array<float, 4> v = it != mat.shaderProps.end() ? it->second : sp.def;
        const QByteArray name = QByteArray::fromStdString(sp.name);
        switch (sp.components) {
        case 1: p->setUniformValue(name.constData(), v[0]); break;
        case 2: p->setUniformValue(name.constData(), QVector2D(v[0], v[1])); break;
        case 3: p->setUniformValue(name.constData(), QVector3D(v[0], v[1], v[2])); break;
        default: p->setUniformValue(name.constData(), QVector4D(v[0], v[1], v[2], v[3])); break;
        }
    }
}

void Renderer::drawSurfaceSide(const Batch& b, const Material& mat, Id matId, const Camera& cam, const RenderStyle& st,
                               const Mat4& model, float fade, float alpha) {
    QOpenGLShaderProgram* p = surfaceProgram(mat);
    p->bind();
    setMat(p, "uMVP", cam.viewProjection() * model);
    setMat(p, "uViewProj", cam.viewProjection());
    setMat(p, "uModel", model);
    p->setUniformValue(uloc(p, "uMask"), curMaskTex_ != 0);   // (units 0, 1: a surface's maps are on 3 .. 10)
    p->setUniformValue(uloc(p, "uMaskTex"), 0);
    p->setUniformValue(uloc(p, "uMaskIndex"), 1);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, curMaskTex_);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, curMaskIndex_);
    {
        Mat4 inv = model.inverted();
        float n[9];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) n[r * 3 + c] = (float)inv.at(c, r); // row-major
        p->setUniformValue(uloc(p, "uNrm"), QMatrix3x3(n));
    }
    setShadowUniforms(p);
    setLightUniforms(p);
    auto vec3 = [](const Vec3& v) { return QVector3D((float)v.x, (float)v.y, (float)v.z); };
    auto rgb = [](const Color& c, float k = 1.0f) { return QVector3D(c.r * k, c.g * k, c.b * k); };
    p->setUniformValue(uloc(p, "uFade"), fade > 0 ? 0.55f : 0.0f);
    p->setUniformValue(uloc(p, "uAlpha"), alpha);
    p->setUniformValue(uloc(p, "uEye"), vec3(cam.eye));
    p->setUniformValue(uloc(p, "uForward"), vec3(cam.forward()));
    p->setUniformValue(uloc(p, "uPerspective"), cam.perspective);
    p->setUniformValue(uloc(p, "uLight"), vec3(lightDir_));
    p->setUniformValue(uloc(p, "uSunOn"), sunOn_);
    p->setUniformValue(uloc(p, "uSunColor"), vec3(sunColor_));
    p->setUniformValue(uloc(p, "uSkyAmbient"), vec3(skyAmbient_));
    p->setUniformValue(uloc(p, "uGroundAmbient"), vec3(groundAmbient_));
    const float keep = sunOn_ ? (float)(0.14 + 0.86 * daylight_) : 1.0f;
    p->setUniformValue(uloc(p, "uEnvSky"), rgb(st.skyColor, keep));
    p->setUniformValue(uloc(p, "uEnvHorizon"), rgb(st.horizonColor, keep));
    p->setUniformValue(uloc(p, "uEnvGround"), rgb(st.groundColor, keep));
    p->setUniformValue(uloc(p, "uHasBase"), mat.hasTexture());
    p->setUniformValue(uloc(p, "uBaseStrength"), mat.baseStrength);
    p->setUniformValue(uloc(p, "uFlipY"), mat.flipNormalY);
    p->setUniformValue(uloc(p, "uEmission"), rgb(mat.emission));
    p->setUniformValue(uloc(p, "uBlend"), mat.blend);
    GLint has[MapSlotCount];
    GLfloat strength[MapSlotCount];
    for (int i = 0; i < MapSlotCount; ++i) {
        has[i] = mat.maps[i].tex.valid() ? 1 : 0;
        strength[i] = mat.maps[i].strength;
    }
    // its surface: relief made of the Height map (no parallax on top of it), the built-in grass, the variation
    const SurfaceSpec& sp = mat.surface;
    if (sp.hasRelief() && sp.pattern == SurfaceSpec::HeightMap) strength[MapHeight] = 0;
    {
        double tw = 1, th = 1;
        mat.tileSize(tw, th);
        const double tile = std::max(1e-6, (tw + th) * 0.5);
        p->setUniformValue(uloc(p, "uVary"), QVector4D(sp.vary ? 1.0f : 0.0f, float(sp.varySeed % 9973u) * 0.6180339f + 0.37f, (float)sp.varyTint,
                                                       (float)(sp.varyScale / tile)));
        p->setUniformValue(uloc(p, "uLayerDensity"), (float)std::max(1.0, std::round(sp.layerDensity * tile)));   // (whole strands a tile: it tiles)
        p->setUniformValue(uloc(p, "uRelief"), sp.hasRelief());
        p->setUniformValue(uloc(p, "uCutout"), mat.cutout);
        p->setUniformValue(uloc(p, "uFoliage"), mat.foliage);
        p->setUniformValue(uloc(p, "uBakeOut"), bakeOut_);
        p->setUniformValue(uloc(p, "uBakeBlend"), bakeBlend_);
        p->setUniformValue(uloc(p, "uBake"), bakeOut_ > 0);
        p->setUniformValue(uloc(p, "uBakeFront"), bakeFront_);
    }
    p->setUniformValueArray(uloc(p, "uHas"), has, MapSlotCount);
    p->setUniformValueArray(uloc(p, "uStrength"), strength, MapSlotCount, 1);
    // Texture units: 2 is the shadow map, the maps follow it.
    static const char* const kSamplers[MapSlotCount] = {"_NormalMap", "_MetallicMap", "_RoughnessMap", "_OcclusionMap",
                                                        "_HeightMap", "_EmissionMap", "_OpacityMap"};
    p->setUniformValue(uloc(p, "_BaseMap"), 3);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, textureFor(matId));
    for (int i = 0; i < MapSlotCount; ++i) {
        p->setUniformValue(kSamplers[i], 4 + i);
        glActiveTexture(GL_TEXTURE4 + i);
        glBindTexture(GL_TEXTURE_2D, textureFor(matId, i));
    }
    glActiveTexture(GL_TEXTURE0);
    setShaderProps(p, mat, matId, false);
    glDrawArrays(GL_TRIANGLES, b.first, b.count);
    for (int i = 0; i <= MapSlotCount; ++i) {
        glActiveTexture(GL_TEXTURE3 + i);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glActiveTexture(GL_TEXTURE0);
}

bool Renderer::bakePage(const Document& doc, int size, const std::vector<BakeBatch>& batches, std::array<std::vector<uint8_t>, 5>& out,
                        int passes) {
    if (!initialized_ || size <= 0) return false;
    syncTextures(doc);
    GLint prevFbo = 0, prevVp[4];
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevFbo);
    glGetIntegerv(GL_VIEWPORT, prevVp);
    GLuint fbo = 0, tex = 0, vao = 0, vbo = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    const bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (complete) {
        // every batch in one buffer
        std::vector<float> all;
        std::vector<std::pair<int, int>> range;
        for (const BakeBatch& b : batches) {
            range.push_back({(int)(all.size() / kBakeStride), (int)(b.verts.size() / kBakeStride)});
            all.insert(all.end(), b.verts.begin(), b.verts.end());
        }
        glGenVertexArrays(1, &vao);
        glGenBuffers(1, &vbo);
        glBindVertexArray(vao);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(all.size() * sizeof(float)), all.empty() ? nullptr : all.data(), GL_STATIC_DRAW);
        const int stride = kBakeStride * sizeof(float);
        const int sizes[8] = {3, 3, 2, 2, 4, 4, 4, 2};
        int at = 0;
        for (int i = 0; i < 8; ++i) {
            glEnableVertexAttribArray(i);
            glVertexAttribPointer(i, sizes[i], GL_FLOAT, GL_FALSE, stride, (void*)(intptr_t)(at * sizeof(float)));
            at += sizes[i];
        }
        glViewport(0, 0, size, size);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_POLYGON_OFFSET_FILL);
        const bool shadowsWere = shadowsOn_;
        shadowsOn_ = false;
        Camera cam;
        const RenderStyle& st = doc.style;
        std::vector<uint8_t> rows(size_t(size) * size * 4);
        for (int pass = 1; pass <= passes; ++pass) {
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            glClearColor(0, 0, 0, 0);
            glClear(GL_COLOR_BUFFER_BIT);
            bakeOut_ = pass;
            for (size_t i = 0; i < batches.size(); ++i) {
                const BakeBatch& bb = batches[i];
                if (range[i].second <= 0) continue;
                if (bb.blend) {
                    glEnable(GL_BLEND);
                    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                } else {
                    glDisable(GL_BLEND);
                }
                bakeFront_ = bb.front;
                bakeBlend_ = bb.blend;
                const Material* mat = bb.material >= 0 ? doc.material(bb.material) : nullptr;
                Batch b;
                b.first = range[i].first;
                b.count = range[i].second;
                glBindVertexArray(vao);
                drawSurfaceSide(b, mat ? *mat : bb.fallback, mat ? bb.material : kNone, cam, st, Mat4(), 0, 1);
            }
            glDisable(GL_BLEND);
            bakeBlend_ = false;
            glFinish();
            glPixelStorei(GL_PACK_ALIGNMENT, 4);
            glReadPixels(0, 0, size, size, GL_RGBA, GL_UNSIGNED_BYTE, rows.data());
            std::vector<uint8_t>& o = out[pass - 1];
            o.resize(rows.size());
            const size_t line = size_t(size) * 4;
            for (int y = 0; y < size; ++y)   // (GL's rows from the bottom; a picture's from the top)
                std::memcpy(o.data() + size_t(size - 1 - y) * line, rows.data() + size_t(y) * line, line);
        }
        bakeOut_ = 0;
        bakeFront_ = true;
        shadowsOn_ = shadowsWere;
        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glDeleteBuffers(1, &vbo);
        glDeleteVertexArrays(1, &vao);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
    glViewport(prevVp[0], prevVp[1], prevVp[2], prevVp[3]);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &tex);
    glEnable(GL_DEPTH_TEST);
    return complete;
}

void Renderer::updateLights(const ModelState& ms) {
    // Directional lights reach everywhere; of the others the strongest count.
    std::vector<const SceneObject*> lights;
    for (const SceneObject& o : ms.objects)
        if (o.alive && !o.hidden && o.enabled && o.isLight() && o.intensity > 0) lights.push_back(&o);
    std::stable_sort(lights.begin(), lights.end(), [](const SceneObject* a, const SceneObject* b) {
        const bool da = a->kind == SceneObject::DirectionalLight, db = b->kind == SceneObject::DirectionalLight;
        return da != db ? da : a->intensity > b->intensity;
    });
    lightCount_ = std::min<int>((int)lights.size(), kMaxLights);
    for (int i = 0; i < lightCount_; ++i) {
        const SceneObject& o = *lights[i];
        const Vec3 d = o.aims() ? (o.pos - o.target).normalized() : Vec3(0, 0, 1);
        const double half = std::clamp(o.coneAngle, 1.0, 179.0) * 0.5 * kPi / 180;
        const double inner = half * (1 - std::clamp(o.softness, 0.0, 1.0));
        const float type = o.kind == SceneObject::SpotLight ? 1 : o.kind == SceneObject::DirectionalLight ? 2 : 0;
        const float k = (float)o.intensity;
        const float vals[] = {(float)o.pos.x, (float)o.pos.y, (float)o.pos.z};
        const float dirs[] = {(float)d.x, (float)d.y, (float)d.z};
        const float cols[] = {o.color.r * k, o.color.g * k, o.color.b * k};
        const float par[] = {type, (float)std::max(o.range, 1e-3), (float)std::cos(half), (float)std::cos(inner)};
        std::copy(vals, vals + 3, lightPos_ + i * 3);
        std::copy(dirs, dirs + 3, lightAim_ + i * 3);
        std::copy(cols, cols + 3, lightColor_ + i * 3);
        std::copy(par, par + 4, lightParam_ + i * 4);
    }
}

void Renderer::setLightUniforms(QOpenGLShaderProgram* p) {
    p->setUniformValue(uloc(p, "uLightCount"), lightCount_);
    if (lightCount_ == 0) return;
    p->setUniformValueArray(uloc(p, "uLightPos"), lightPos_, lightCount_, 3);
    p->setUniformValueArray(uloc(p, "uLightDir"), lightAim_, lightCount_, 3);
    p->setUniformValueArray(uloc(p, "uLightColor"), lightColor_, lightCount_, 3);
    p->setUniformValueArray(uloc(p, "uLightParam"), lightParam_, lightCount_, 4);
}

void Renderer::drawObjects(const Document& doc, const Camera& cam, double dpr) {
    const auto& st = doc.state;
    std::vector<float> lines, dashed;
    for (Id i = 0; i < (Id)st.objects.size(); ++i) {
        const SceneObject& o = st.objects[i];
        if (!o.alive || o.hidden) continue;
        const bool sel = doc.selection.objects.count(i) > 0;
        Color c = sel ? Color::rgb8(0, 0, 255)
                : o.kind == SceneObject::SpawnPoint ? Color::rgb8(40, 150, 50)
                : !o.isLight() ? Color::rgb8(40, 40, 40)
                : o.enabled    ? Color::rgb8(225, 150, 0)
                               : Color::rgb8(150, 150, 150);
        const double px = std::max(cam.pixelSize(o.pos), 1e-6);
        auto circle = [&](const Vec3& center, const Vec3& a, const Vec3& b, double r, int n = 20) {
            for (int k = 0; k < n; ++k) {
                const double t0 = 2 * kPi * k / n, t1 = 2 * kPi * (k + 1) / n;
                pushLine(lines, center + (a * std::cos(t0) + b * std::sin(t0)) * r, center + (a * std::cos(t1) + b * std::sin(t1)) * r, c);
            }
        };
        const Vec3 aim = o.aims() ? (o.target - o.pos).normalized() : Vec3(0, 0, -1);
        Vec3 u, v;
        planeBasis(aim, u, v);
        if (o.kind == SceneObject::SpawnPoint) {
            // A player's size where they come in: a ring on the ground, a figure 1.8 m tall, an arrow the way they face.
            Vec3 face = o.target - o.pos;
            face.z = 0;
            face = face.length2() < 1e-12 ? Vec3(0, 1, 0) : face.normalized();
            const Vec3 side(face.y, -face.x, 0), up(0, 0, 1);
            circle(o.pos, Vec3(1, 0, 0), Vec3(0, 1, 0), 0.35, 28);
            pushLine(lines, o.pos, o.pos + up * 1.45, c);
            circle(o.pos + up * 1.62, face, up, 0.15, 16);
            circle(o.pos + up * 1.62, side, up, 0.15, 16);
            pushLine(lines, o.pos + up * 1.25 - side * 0.3, o.pos + up * 1.25 + side * 0.3, c);
            pushLine(lines, o.pos + up * 0.9 - side * 0.15, o.pos + up * 0.9 + side * 0.15, c);
            pushLine(lines, o.pos + up * 0.9 - side * 0.15, o.pos - side * 0.15, c);
            pushLine(lines, o.pos + up * 0.9 + side * 0.15, o.pos + side * 0.15, c);
            const Vec3 tip = o.pos + face * 0.9 + up * 0.02;
            pushLine(lines, o.pos + face * 0.35 + up * 0.02, tip, c);
            pushLine(lines, tip, tip - face * 0.2 + side * 0.12, c);
            pushLine(lines, tip, tip - face * 0.2 - side * 0.12, c);
        } else if (o.kind == SceneObject::ViewCamera) {
            // A small frustum in the camera's own axes.
            Vec3 right = aim.cross(Vec3(0, 0, 1));
            right = right.length2() < 1e-9 ? u : right.normalized();
            const Vec3 up = right.cross(aim);
            const double depth = px * 34;
            const double h = std::tan(o.fov * 0.5 * kPi / 180) * depth, w = h * 16.0 / 9.0;
            const Vec3 e = o.pos + aim * depth;
            const Vec3 k[4] = {e - right * w - up * h, e + right * w - up * h, e + right * w + up * h, e - right * w + up * h};
            for (int j = 0; j < 4; ++j) {
                pushLine(lines, o.pos, k[j], c);
                pushLine(lines, k[j], k[(j + 1) % 4], c);
            }
            pushLine(lines, e + up * (h * 1.1) - right * (w * 0.3), e + up * (h * 1.5), c);
            pushLine(lines, e + up * (h * 1.5), e + up * (h * 1.1) + right * (w * 0.3), c);
        } else {
            const double r = px * 9;
            circle(o.pos, Vec3(1, 0, 0), Vec3(0, 1, 0), r);
            circle(o.pos, Vec3(1, 0, 0), Vec3(0, 0, 1), r);
            circle(o.pos, Vec3(0, 1, 0), Vec3(0, 0, 1), r);
            if (o.kind == SceneObject::PointLight) {
                for (int s = 0; s < 3; ++s) {
                    Vec3 d;
                    d[s] = 1;
                    pushLine(lines, o.pos + d * (r * 1.3), o.pos + d * (r * 2), c);
                    pushLine(lines, o.pos - d * (r * 1.3), o.pos - d * (r * 2), c);
                }
            } else if (o.kind == SceneObject::SpotLight) {
                const double dist = (o.target - o.pos).length();
                const double cr = std::tan(std::clamp(o.coneAngle, 1.0, 170.0) * 0.5 * kPi / 180) * dist;
                circle(o.target, u, v, cr, 32);
                for (int s = 0; s < 4; ++s) {
                    const double t = s * kPi * 0.5;
                    pushLine(lines, o.pos, o.target + (u * std::cos(t) + v * std::sin(t)) * cr, c);
                }
            } else {
                // Parallel rays.
                for (int s = 0; s < 4; ++s) {
                    const double t = s * kPi * 0.5;
                    const Vec3 start = o.pos + (u * std::cos(t) + v * std::sin(t)) * r;
                    pushLine(lines, start, start + aim * (px * 40), c);
                }
            }
        }
        if (sel && o.aims()) pushLine(dashed, o.pos, o.target, c);
    }
    glDisable(GL_DEPTH_TEST);
    drawLines(lines, cam, 1.3f, Dash::None, dpr);
    drawLines(dashed, cam, 1.0f, Dash::Dashed, dpr);
    glEnable(GL_DEPTH_TEST);
}

void Renderer::updateSun(const RenderStyle& st) {
    sunOn_ = st.sun;
    lightDir_ = st.sun ? st.sunDirection() : kLightDir;
    if (!st.sun) return;
    // Warm and dim near the horizon, gone below it; the sky fades a little later.
    const double h = lightDir_.z;
    const double above = std::clamp((h + 0.02) / 0.12, 0.0, 1.0);
    const double high = std::clamp(h / 0.35, 0.0, 1.0);
    const double I = std::max(st.sunIntensity, 0.0);
    const Vec3 warm(1.0, 0.55, 0.28), white(1.0, 0.96, 0.86);
    sunColor_ = lerp(warm, white, high) * (0.62 * I * above * above * (3 - 2 * above));
    daylight_ = std::clamp((h + 0.12) / 0.45, 0.0, 1.0);
    const double amb = 0.22 + 0.78 * daylight_;
    skyAmbient_ = Vec3(0.46, 0.50, 0.56) * amb;
    groundAmbient_ = Vec3(0.36, 0.34, 0.30) * amb;
}

void Renderer::setShadowUniforms(QOpenGLShaderProgram* p) {
    p->setUniformValue(uloc(p, "uShadows"), shadowsOn_);
    setMat(p, "uLightVP", lightVP_);
    p->setUniformValue(uloc(p, "uShadowBias"), (float)shadowBias_);
    p->setUniformValue(uloc(p, "uShadowMap"), 2);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, shadowTex_);
    // Near map (Game Mode): always on units of their own so the shadow and
    // plain samplers never share a unit, even when it is off.
    p->setUniformValue(uloc(p, "uNearOn"), nearOn_);
    setMat(p, "uNearVP", nearVP_);
    p->setUniformValue(uloc(p, "uNearBias"), (float)nearBias_);
    p->setUniformValue(uloc(p, "uPenumbra"), (float)penumbra_);
    p->setUniformValue(uloc(p, "uShadowSearch"), (float)shadowSearch_);
    p->setUniformValue(uloc(p, "uNearMap"), kNearUnit);
    p->setUniformValue(uloc(p, "uNearDepth"), kNearUnit + 1);
    glActiveTexture(GL_TEXTURE0 + kNearUnit);
    glBindTexture(GL_TEXTURE_2D, nearTex_ ? nearTex_ : shadowTex_);
    glActiveTexture(GL_TEXTURE0 + kNearUnit + 1);
    glBindTexture(GL_TEXTURE_2D, nearTex_ ? nearTex_ : shadowTex_);
    glBindSampler(kNearUnit + 1, rawSampler_);
    // Ray traced shadows: buffers on units of their own (always bound, even off).
    p->setUniformValue(uloc(p, "uRtOn"), rtOn_);
    p->setUniformValue(uloc(p, "uRtEps"), (float)rtEps_);
    p->setUniformValue(uloc(p, "uRtSun"), QVector3D((float)lightDir_.x, (float)lightDir_.y, (float)lightDir_.z));
    p->setUniformValue(uloc(p, "uRtSunRadius"), (float)std::tan(0.6 * kPi / 180));
    p->setUniformValue(uloc(p, "uRtLights"), rtOn_ ? std::min(lightCount_, 8) : 0);
    p->setUniformValue(uloc(p, "uRtLightSize"), (float)std::clamp(rayScene_.radius() * 0.004, 0.02, 0.15));
    p->setUniformValue(uloc(p, "uRtInstBase"), rtInstBase_);
    static const char* const kRtNames[3] = {"uRtNodes", "uRtTris", "uRtScene"};
    for (int k = 0; k < 3; ++k) {
        p->setUniformValue(kRtNames[k], kRtUnit + k);
        glActiveTexture(GL_TEXTURE0 + kRtUnit + k);
        glBindTexture(GL_TEXTURE_BUFFER, rtTex_[k]);
    }
    glActiveTexture(GL_TEXTURE0);
}

void Renderer::uploadRayScene(const std::vector<std::pair<const MeshGpu*, Mat4>>& casters) {
    for (const auto& [g, xf] : casters) rayScene_.setMesh(g, g->revision, g->faceTris);
    rayScene_.endMeshes();
    rayScene_.clearInstances();
    for (const auto& [g, xf] : casters) rayScene_.addInstance(g, xf);
    rayScene_.buildTop();
    auto upload = [&](int k, const std::vector<float>& data) {
        glBindBuffer(GL_TEXTURE_BUFFER, rtTbo_[k]);
        glBufferData(GL_TEXTURE_BUFFER, (GLsizeiptr)(data.size() * sizeof(float)), data.data(), GL_DYNAMIC_DRAW);
    };
    if (rtUploadedRev_ != rayScene_.meshDataRevision()) {
        upload(0, rayScene_.nodes());
        upload(1, rayScene_.tris());
        rtUploadedRev_ = rayScene_.meshDataRevision();
    }
    std::vector<float> scene = rayScene_.top();
    rtInstBase_ = (int)(scene.size() / 4);
    scene.insert(scene.end(), rayScene_.instances().begin(), rayScene_.instances().end());
    upload(2, scene);
    glBindBuffer(GL_TEXTURE_BUFFER, 0);
    rtEps_ = std::clamp(rayScene_.radius() * 5e-5, 1e-4, 0.02);
}

bool Renderer::renderSceneDepth(const std::vector<std::pair<const MeshGpu*, Mat4>>& meshes, const Camera& cam) {
    // The widget renders into its own framebuffer: remember it before
    // (re)creating the targets binds theirs.
    GLint prevFbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevFbo);
    const bool ready = ensureAoTargets(vpW_, vpH_);
    if (ready) {
        glBindFramebuffer(GL_FRAMEBUFFER, aoDepthFbo_);
        glClear(GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
        if (culling_) glEnable(GL_CULL_FACE);
        for (const auto& [g, xf] : meshes) {
            if (xf.det3() < 0) glFrontFace(GL_CW);
            for (const MeshChunk& c : g->chunks) {
                glBindVertexArray(c.vao);
                for (const Batch& b : c.batches)
                    if (!b.transparent && !b.paint && !b.shell && !b.cutout) drawBatchDepth(b, cam.viewProjection(), xf);
            }
            glFrontFace(GL_CCW);
        }
        glDisable(GL_CULL_FACE);
        glBindVertexArray(0);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
    return ready;
}

void Renderer::drawLightRays(const std::vector<std::pair<const MeshGpu*, Mat4>>& meshes, const Camera& cam, const RenderStyle& st,
                             bool haveDepth) {
    if (st.lightRays <= 0.001) return;
    if (!haveDepth && !renderSceneDepth(meshes, cam)) return;
    volumeProg_->bind();
    setShadowUniforms(volumeProg_.get());
    setLightUniforms(volumeProg_.get());
    setMat(volumeProg_.get(), "uInvVP", cam.viewProjection().inverted());
    volumeProg_->setUniformValue(uloc(volumeProg_.get(), "uEye"), QVector3D((float)cam.eye.x, (float)cam.eye.y, (float)cam.eye.z));
    volumeProg_->setUniformValue(uloc(volumeProg_.get(), "uDensity"), (float)(0.015 * st.lightRays));
    volumeProg_->setUniformValue(uloc(volumeProg_.get(), "uLampDensity"), (float)(0.35 * st.lightRays));
    volumeProg_->setUniformValue(uloc(volumeProg_.get(), "uMaxDist"), (float)std::clamp(rayScene_.radius() * 3.0, 20.0, 150.0));
    volumeProg_->setUniformValue(uloc(volumeProg_.get(), "uSunShafts"), shadowsOn_ && sunOn_ && lightDir_.z > 0.02);
    volumeProg_->setUniformValue(uloc(volumeProg_.get(), "uSunCol"), QVector3D((float)sunColor_.x, (float)sunColor_.y, (float)sunColor_.z));
    volumeProg_->setUniformValue(uloc(volumeProg_.get(), "uVolLights"), std::min(lightCount_, 4));
    volumeProg_->setUniformValue(uloc(volumeProg_.get(), "uDepth"), 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, aoDepthTex_);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ZERO, GL_ONE); // add light, keep the frame opaque
    glBindVertexArray(skyVao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glBindTexture(GL_TEXTURE_2D, 0);
}

bool Renderer::ensureNearShadowMap() {
    if (nearFbo_) return true;
    // Made in the middle of a frame: leave the frame's own target bound.
    GLint prevFbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
    glGenTextures(1, &nearTex_);
    glBindTexture(GL_TEXTURE_2D, nearTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT32F, kNearShadowSize, kNearShadowSize, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glBindTexture(GL_TEXTURE_2D, 0);
    glGenFramebuffers(1, &nearFbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, nearFbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, nearTex_, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    const bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
    if (!ok) {
        glDeleteFramebuffers(1, &nearFbo_);
        glDeleteTextures(1, &nearTex_);
        nearFbo_ = nearTex_ = 0;
    }
    return ok;
}

void Renderer::drawShadowCasters(unsigned fbo, int size, const Mat4& vp, const std::vector<std::pair<const MeshGpu*, Mat4>>& casters) {
    GLint prevFbo = 0, prevVp[4];
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevFbo);
    glGetIntegerv(GL_VIEWPORT, prevVp);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glViewport(0, 0, size, size);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(2.0f, 4.0f);
    for (const auto& [g, xf] : casters)
        for (const MeshChunk& c : g->chunks) {
            glBindVertexArray(c.vao);
            for (const Batch& b : c.batches)
                if (!b.transparent && !b.paint && !b.shell && !b.cutout) drawBatchDepth(b, vp, xf);
        }
    glBindVertexArray(0);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
    glViewport(prevVp[0], prevVp[1], prevVp[2], prevVp[3]);
}

void Renderer::renderNearShadowMap(const std::vector<std::pair<const MeshGpu*, Mat4>>& casters, const Camera& cam, const Vec3& mn, const Vec3& mx) {
    nearOn_ = false;
    if (!ensureNearShadowMap()) return;
    // The area around the camera, a little ahead of it, in the sun's view.
    const double R = std::clamp(nearShadowRadius_, 2.0, 500.0);
    const Vec3 focus = cam.eye + cam.forward() * (R * 0.45);
    Mat4 view = Mat4::lookAt(Vec3(), -lightDir_, std::fabs(lightDir_.z) > 0.99 ? Vec3(0, 1, 0) : Vec3(0, 0, 1));
    // Snap the centre to whole map texels so the shadows do not shimmer as
    // the camera moves.
    Vec3 lc = view.transformPoint(focus);
    const double texel = 2 * R / kNearShadowSize;
    lc.x = std::floor(lc.x / texel) * texel;
    lc.y = std::floor(lc.y / texel) * texel;
    // Depth range: everything of the model (and the ground) that can cast
    // onto the area, along the light.
    double zmin = 1e300, zmax = -1e300;
    for (int i = 0; i < 8; ++i) {
        const Vec3 corner((i & 1) ? mx.x : mn.x, (i & 2) ? mx.y : mn.y, (i & 4) ? mx.z : std::min(mn.z, 0.0));
        const double z = view.transformPoint(corner).z;
        zmin = std::min(zmin, z);
        zmax = std::max(zmax, z);
    }
    const double groundZ = view.transformPoint(Vec3(focus.x, focus.y, 0)).z;
    zmin = std::min({zmin, lc.z - R, groundZ - R});
    zmax = std::max({zmax, lc.z + R, groundZ + R});
    // View looks down -z: near/far are the negated z range.
    const Mat4 proj = Mat4::ortho(lc.x - R, lc.x + R, lc.y - R, lc.y + R, -zmax - 1.0, -zmin + 1.0);
    nearVP_ = proj * view;
    nearBias_ = texel * 1.5;
    // Penumbra: the sun's disc (about 0.53°, a little wider looks natural)
    // widens the shadow edge by tan(angle) per meter between caster and
    // receiver; in map uv per unit of stored depth.
    const double depthRange = (-zmin + 1.0) - (-zmax - 1.0);
    penumbra_ = depthRange * std::tan(0.75 * kPi / 180) / (2 * R);
    // Look for casters up to 12 m above the receiver.
    shadowSearch_ = 12.0 * std::tan(0.75 * kPi / 180) / (2 * R);
    drawShadowCasters(nearFbo_, kNearShadowSize, nearVP_, casters);
    nearOn_ = true;
}

void Renderer::freeAoTargets() {
    if (aoDepthFbo_) glDeleteFramebuffers(1, &aoDepthFbo_);
    if (aoFbo_) glDeleteFramebuffers(1, &aoFbo_);
    if (aoDepthTex_) glDeleteTextures(1, &aoDepthTex_);
    if (aoTex_) glDeleteTextures(1, &aoTex_);
    aoDepthFbo_ = aoFbo_ = aoDepthTex_ = aoTex_ = 0;
    aoW_ = aoH_ = 0;
}

bool Renderer::ensureAoTargets(int w, int h) {
    if (aoDepthFbo_ && aoW_ == w && aoH_ == h) return true;
    freeAoTargets();
    auto tex = [&](unsigned& t, GLint internal, GLenum format, GLenum type) {
        glGenTextures(1, &t);
        glBindTexture(GL_TEXTURE_2D, t);
        glTexImage2D(GL_TEXTURE_2D, 0, internal, w, h, 0, format, type, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    };
    tex(aoDepthTex_, GL_DEPTH_COMPONENT24, GL_DEPTH_COMPONENT, GL_FLOAT);
    tex(aoTex_, GL_R8, GL_RED, GL_UNSIGNED_BYTE);
    glBindTexture(GL_TEXTURE_2D, 0);
    glGenFramebuffers(1, &aoDepthFbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, aoDepthFbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, aoDepthTex_, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glGenFramebuffers(1, &aoFbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, aoFbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, aoTex_, 0);
    ok = ok && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (!ok) freeAoTargets();
    aoW_ = w;
    aoH_ = h;
    return ok;
}

void Renderer::drawAmbientOcclusion(const std::vector<std::pair<const MeshGpu*, Mat4>>& meshes, const Camera& cam) {
    GLint prevFbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevFbo);
    // 1. Depth of the opaque faces.
    if (!renderSceneDepth(meshes, cam)) return;

    // 2. Occlusion from that depth.
    const Mat4 proj = cam.projection();
    const double radius = std::clamp(cam.distance() * 0.04, 0.01, 5.0);
    glDisable(GL_DEPTH_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, aoFbo_);
    aoProg_->bind();
    setMat(aoProg_.get(), "uProj", proj);
    setMat(aoProg_.get(), "uInvProj", proj.inverted());
    aoProg_->setUniformValue(uloc(aoProg_.get(), "uRadius"), (float)radius);
    aoProg_->setUniformValue(uloc(aoProg_.get(), "uTexel"), QVector2D(1.0f / vpW_, 1.0f / vpH_));
    aoProg_->setUniformValue(uloc(aoProg_.get(), "uDepth"), 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, aoDepthTex_);
    glBindVertexArray(skyVao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    // 3. Blurred and multiplied over the shaded faces.
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
    aoBlendProg_->bind();
    setMat(aoBlendProg_.get(), "uInvProj", proj.inverted());
    aoBlendProg_->setUniformValue(uloc(aoBlendProg_.get(), "uTexel"), QVector2D(1.0f / vpW_, 1.0f / vpH_));
    aoBlendProg_->setUniformValue(uloc(aoBlendProg_.get(), "uStrength"), 0.85f);
    aoBlendProg_->setUniformValue(uloc(aoBlendProg_.get(), "uDepth"), 0);
    aoBlendProg_->setUniformValue(uloc(aoBlendProg_.get(), "uAo"), 1);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, aoTex_);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ZERO, GL_SRC_COLOR);
    glDepthMask(GL_FALSE);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindVertexArray(0);
    glEnable(GL_DEPTH_TEST);
}

void Renderer::renderShadowMap(const std::vector<std::pair<const MeshGpu*, Mat4>>& casters, const Vec3& mn, const Vec3& mx) {
    // Orthographic sun view fitted around the model's bounding sphere; the depth
    // range reaches down to the ground plane so ground shadows are covered.
    Vec3 c = (mn + mx) * 0.5;
    double r = std::max((mx - mn).length() * 0.5, 0.5);
    double below = std::max(0.0, c.z + r) / std::max(lightDir_.z, 0.1); // centre to ground along the light
    Mat4 view = Mat4::lookAt(c + lightDir_ * (r * 2), c, Vec3(0, 0, 1));
    lightVP_ = Mat4::ortho(-r, r, -r, r, r * 0.5, r * 3 + below) * view;
    shadowBias_ = 2 * r / kShadowSize * 1.5;
    drawShadowCasters(shadowFbo_, kShadowSize, lightVP_, casters);
}

void Renderer::collectEdges(const Mesh& m, const Mat4& model, const Document& doc, const Camera& cam,
                            const Preview& preview, bool active, bool faded, EdgeLists& out, bool solid) {
    const RenderStyle& st = doc.style;
    const bool identity = model.isIdentity();
    const bool persp = cam.perspective;
    const Vec3 eye = cam.eye, fwd = cam.forward();
    auto facing = [&](Id f, const Vec3& p) {
        Vec3 viewDir = persp ? (eye - p) : -fwd;
        Vec3 n = identity ? m.faces[f].normal : transformCovector(model, m.faces[f].normal);
        return n.dot(viewDir) > 0;
    };
    const bool drawEdges = st.edges || st.faceStyle == RenderStyle::Wireframe;
    // Nothing of this mesh would be drawn: no edges, no hidden ones, no selection.
    const bool anySelected = active && (!doc.selection.edges.empty() || !preview.highlightEdges.empty());
    if (!drawEdges && !st.showHidden && !anySelected) return;
    Color edgeColor = st.edgeColor;
    // A solid component (View > Edge Style > Highlight Solids): green edges.
    if (solid) edgeColor = Color::rgb8(0, 150, 60);
    // Faded geometry keeps its edges, just dimmer than the open component's.
    if (faded) edgeColor = Color(edgeColor.r * 0.5f + 0.42f, edgeColor.g * 0.5f + 0.42f, edgeColor.b * 0.5f + 0.42f, 0.9f);
    for (Id e = 0; e < (Id)m.edges.size(); ++e) {
        const Edge& E = m.edges[e];
        if (!E.alive) continue;
        const Vec3 a = identity ? m.pos(E.v[0]) : model.transformPoint(m.pos(E.v[0]));
        const Vec3 b = identity ? m.pos(E.v[1]) : model.transformPoint(m.pos(E.v[1]));
        bool isSel = active && (doc.selection.edges.count(e) || preview.highlightEdges.count(e));
        // Silhouette test.
        bool isProfile = false;
        int nf = 0;
        Id f0 = kNone, f1 = kNone;
        for (Id f : m.edgeFaces(e)) {
            if (!m.faces[f].alive || m.faces[f].hidden) continue;
            if (nf == 0) f0 = f; else if (nf == 1) f1 = f;
            ++nf;
        }
        Vec3 mid = (a + b) * 0.5;
        if (culling_ && nf > 0 && !isSel) {
            // Every face of this edge is culled: it would hang in empty space.
            bool anyFront = false;
            for (Id f : m.edgeFaces(e))
                if (m.faces[f].alive && !m.faces[f].hidden && facing(f, mid)) anyFront = true;
            if (!anyFront) continue;
        }
        if (nf == 1) isProfile = true;
        else if (nf == 2) isProfile = facing(f0, mid) != facing(f1, mid);
        if (st.faceStyle == RenderStyle::Wireframe) isProfile = false;

        std::vector<float>& normal = faded ? out.faded : out.normal;
        std::vector<float>& profile = faded ? out.fadedProfile : out.profile;
        if (E.hidden || E.soft) {
            if (isSel) pushLine(out.selected, a, b, Color::rgb8(0, 0, 255));
            else if (st.profiles && isProfile && E.soft && !E.hidden && drawEdges) pushLine(profile, a, b, edgeColor);
            else if (st.showHidden && !faded) pushLine(out.hidden, a, b, Color::rgb8(110, 110, 110));
            continue;
        }
        if (isSel) {
            pushLine(out.selected, a, b, Color::rgb8(0, 0, 255));
            continue;
        }
        if (!drawEdges) continue;
        if (st.profiles && isProfile) pushLine(profile, a, b, edgeColor);
        else pushLine(normal, a, b, edgeColor);
    }
}

void Renderer::render(const Document& doc, const Camera& cam, const Preview& preview, double dpr) {
    if (!initialized_) return;
    animated_ = false;
    frameDoc_ = &doc;
    const ModelState& ms = doc.state;
    const RenderStyle& st = doc.style;
    vpW_ = (int)std::lround(cam.width * dpr);
    vpH_ = (int)std::lround(cam.height * dpr);
    glViewport(0, 0, vpW_, vpH_);
    // QPainter on the previous frame leaves its state behind: drawing text, for
    // one, keeps a blend mode on that would wash this whole frame out to white.
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_STENCIL_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glActiveTexture(GL_TEXTURE0);
    glClearColor(st.background.r, st.background.g, st.background.b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDisable(GL_CULL_FACE);
    if (st.antialiasing) glEnable(GL_MULTISAMPLE);
    else glDisable(GL_MULTISAMPLE);

    if (builtMatRevision_ != doc.materialsRevision) {
        syncTextures(doc);
        builtMatRevision_ = doc.materialsRevision;
    }
    // Forget definitions that no longer exist.
    for (auto it = defs_.begin(); it != defs_.end();) {
        if (it->first >= (Id)ms.defs.size()) {
            freeMesh(it->second);
            it = defs_.erase(it);
        } else {
            ++it;
        }
    }

    // While a component is open, it is drawn normally and everything else
    // (loose geometry and other instances) faded.
    const bool editing = ms.editing != kNone;
    const Id editDef = editing ? ms.instances[ms.editing].def : kNone;
    struct Placed {
        Id inst, def;
        Mat4 xf;
        bool active;
        bool seen = true; // inside the view (else only a shadow caster)
    };
    std::vector<Placed> placed;
    const Mat4 viewProj = cam.viewProjection();
    for (const PlacedInstance& p : placedInstances(ms))
        if (p.inst != ms.editing) {
            Placed q{p.inst, p.def, p.xf, p.active};
            q.seen = !outsideView(meshGpu(doc, p.def), p.xf, viewProj);
            placed.push_back(q);
        }
    const MeshGpu& activeGpu = meshGpu(doc, editDef);
    const Mesh& active = ms.activeMesh();

    updateSun(st);
    updateLights(ms);
    culling_ = st.backfaceCulling && !st.xray && st.faceStyle != RenderStyle::Wireframe;
    shadowsOn_ = false;
    nearOn_ = false;
    rtOn_ = false;
    const bool solidStyle = st.faceStyle != RenderStyle::Wireframe && st.faceStyle != RenderStyle::HiddenLine;
    const bool cinematic = st.cinematic && solidStyle;
    if (cinematic) {
        std::vector<std::pair<const MeshGpu*, Mat4>> casters{{&activeGpu, Mat4()}};
        if (editing) casters.push_back({&meshGpu(doc, kNone), Mat4()});
        for (const Placed& p : placed) casters.push_back({&meshGpu(doc, p.def), p.xf});
        uploadRayScene(casters);
        rtOn_ = !rayScene_.empty();
    }
    if ((st.shadows || cinematic) && lightDir_.z > 0.02 && solidStyle) {
        Vec3 mn, mx, amn, amx;
        bool any = false, anyActive = false;
        modelBounds(ms, mn, mx, any);
        active.bounds(amn, amx, anyActive);
        if (anyActive) {
            if (!any) mn = amn, mx = amx;
            for (int k = 0; k < 3; ++k) mn[k] = std::min(mn[k], amn[k]), mx[k] = std::max(mx[k], amx[k]);
            any = true;
        }
        if (any) {
            std::vector<std::pair<const MeshGpu*, Mat4>> casters{{&activeGpu, Mat4()}};
            if (editing) casters.push_back({&meshGpu(doc, kNone), Mat4()});
            for (const Placed& p : placed) casters.push_back({&meshGpu(doc, p.def), p.xf});
            renderShadowMap(casters, mn, mx);
            shadowsOn_ = true;
            if (softShadows_ || cinematic) renderNearShadowMap(casters, cam, mn, mx);
        }
    }

    drawBackground(doc, cam);
    drawMeshFaces(activeGpu, doc, cam, Mat4(), 0.0f);
    for (const Placed& p : placed)
        if (p.active && p.seen) drawMeshFaces(meshGpu(doc, p.def), doc, cam, p.xf, 0.0f);
    {
        std::vector<std::pair<const MeshGpu*, Mat4>> meshes{{&activeGpu, Mat4()}};
        for (const Placed& p : placed)
            if (p.active && p.seen) meshes.push_back({&meshGpu(doc, p.def), p.xf});
        const bool ao = st.ambientOcclusion && !st.xray && st.faceStyle != RenderStyle::Wireframe;
        if (ao) drawAmbientOcclusion(meshes, cam);
        if (cinematic && !st.xray) drawLightRays(meshes, cam, st, ao);
    }

    // Selection / highlight stipple over faces.
    {
        std::vector<float> sel;
        auto addFace = [&](Id f) {
            if (f >= 0 && f < (Id)activeGpu.faceTris.size())
                sel.insert(sel.end(), activeGpu.faceTris[f].begin(), activeGpu.faceTris[f].end());
        };
        if (!preview.hideFaceSelection)
            for (Id f : doc.selection.faces) addFace(f);
        for (Id f : preview.highlightFaces)
            if (!doc.selection.faces.count(f)) addFace(f);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(-1.0f, -1.0f);
        if (culling_) glEnable(GL_CULL_FACE);
        drawOverlayFaces(sel, cam, Color::rgb8(0, 0, 220), true);
        glDisable(GL_CULL_FACE);
        glDisable(GL_POLYGON_OFFSET_FILL);
    }

    // Edges.
    EdgeLists el;
    // Solid components stand out from open ones (only components: loose
    // geometry is not one thing).
    auto solidDef = [&](Id def) { return st.highlightSolids && def != kNone && isSolidCached(ms.defs[def].mesh); };
    collectEdges(active, Mat4(), doc, cam, preview, true, false, el, solidDef(editDef));
    if (editing) collectEdges(ms.mesh, Mat4(), doc, cam, preview, false, true, el);
    for (const Placed& p : placed)
        if (p.seen) collectEdges(ms.defs[p.def].mesh, p.xf, doc, cam, preview, false, !p.active, el, solidDef(p.def));

    // Component boxes: selected / hovered instances, and the open one.
    std::vector<float> boxes, openBox;
    auto addBox = [&](Id inst, std::vector<float>& out, const Color& c) {
        Vec3 k[8];
        if (!instanceBoxCorners(ms, inst, k)) return;
        static const int E[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
        for (const auto& ed : E) pushLine(out, k[ed[0]], k[ed[1]], c);
    };
    if (editing) addBox(ms.editing, openBox, Color::rgb8(90, 90, 90));
    for (Id i : doc.selection.instances) addBox(i, boxes, Color::rgb8(0, 0, 255));
    for (Id i : preview.highlightInstances)
        if (!doc.selection.instances.count(i)) addBox(i, boxes, Color::rgb8(80, 80, 255));

    if (st.xray) glDisable(GL_DEPTH_TEST);
    drawLines(el.normal, cam, 1.0f, Dash::None, dpr);
    drawLines(el.profile, cam, st.profileWidth, Dash::None, dpr);
    drawLines(el.hidden, cam, 1.0f, Dash::Dashed, dpr);
    if (st.backEdges && !st.xray && st.faceStyle != RenderStyle::Wireframe) {
        glDepthFunc(GL_GREATER);
        glDepthMask(GL_FALSE);
        std::vector<float> back = el.normal;
        back.insert(back.end(), el.profile.begin(), el.profile.end());
        drawLines(back, cam, 1.0f, Dash::Dashed, dpr);
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_LEQUAL);
    }
    glEnable(GL_DEPTH_TEST);

    if (editing) {
        // Faded rest of the model, translucent over the open component.
        drawMeshFaces(meshGpu(doc, kNone), doc, cam, Mat4(), 0.35f);
        for (const Placed& p : placed)
            if (!p.active && p.seen) drawMeshFaces(meshGpu(doc, p.def), doc, cam, p.xf, 0.35f);
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA); // the framebuffer itself stays opaque
        glDepthMask(GL_FALSE);
        drawLines(el.faded, cam, 1.0f, Dash::None, dpr);
        drawLines(el.fadedProfile, cam, std::max(1.0f, st.profileWidth * 0.7f), Dash::None, dpr);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
        glDisable(GL_DEPTH_TEST);
        drawLines(openBox, cam, 1.0f, Dash::Dashed, dpr);
        glEnable(GL_DEPTH_TEST);
    }
    drawLines(el.selected, cam, 1.8f, Dash::None, dpr);
    drawLines(boxes, cam, 1.5f, Dash::None, dpr);

    // Guides.
    if (st.showGuides && !doc.state.guides.empty()) {
        std::vector<float> g;
        for (const Guide& gd : doc.state.guides) {
            if (gd.kind != Guide::Line) continue;
            pushLine(g, gd.p - gd.dir * 2e4, gd.p + gd.dir * 2e4, Color::rgb8(60, 60, 60, 220));
        }
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA); // the framebuffer itself stays opaque
        drawLines(g, cam, 1.0f, Dash::Dashed, dpr);
        glDisable(GL_BLEND);
    }

    // Axes.
    if (st.showAxes) {
        std::vector<float> pos, neg;
        const double L = 2e4;
        for (int i = 0; i < 3; ++i) {
            Vec3 d;
            d[i] = 1;
            pushLine(pos, Vec3(), d * L, axisColor(i));
            pushLine(neg, Vec3(), d * -L, axisColor(i));
        }
        // Positive halves solid, negative halves dotted.
        drawLines(pos, cam, 1.4f, Dash::None, dpr);
        drawLines(neg, cam, 1.4f, Dash::Dotted, dpr);
    }

    if (st.showObjects && !ms.objects.empty()) drawObjects(doc, cam, dpr);

    // Tool preview.
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA); // the framebuffer itself stays opaque
    for (const Preview::Poly& p : preview.polys) {
        if (p.pts.size() < 3) continue;
        std::vector<float> tris;
        Vec3 n = newellNormal((int)p.pts.size(), [&](int i) { return p.pts[i]; });
        if (n.length2() < 1e-20) continue;
        Vec3 u, v;
        planeBasis(n, u, v);
        std::vector<std::vector<Vec2>> loops(1);
        for (const Vec3& q : p.pts) loops[0].emplace_back(q.dot(u), q.dot(v));
        for (const auto& t : triangulatePolygon(loops))
            for (int k : t) {
                tris.push_back((float)p.pts[k].x);
                tris.push_back((float)p.pts[k].y);
                tris.push_back((float)p.pts[k].z);
            }
        glDepthMask(GL_FALSE);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(-1.0f, -1.0f);
        drawOverlayFaces(tris, cam, p.color, false);
        glDisable(GL_POLYGON_OFFSET_FILL);
        glDepthMask(GL_TRUE);
    }
    // Group preview lines by (width, dash, depth).
    std::map<std::tuple<float, int, bool>, std::vector<float>> groups;
    for (const Preview::Line& l : preview.lines) pushLine(groups[{l.width, (int)l.dash, l.depthTest}], l.a, l.b, l.color);
    for (auto& [k, data] : groups) {
        if (std::get<2>(k)) glEnable(GL_DEPTH_TEST);
        else glDisable(GL_DEPTH_TEST);
        drawLines(data, cam, std::get<0>(k), (Dash)std::get<1>(k), dpr);
    }
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glUseProgram(0);
}

} // namespace forma
