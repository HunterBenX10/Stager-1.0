// WebViewerTemplate.h - the single-file web viewer Stager exports (File > Export web viewer).
// A small WebGL2 viewer: skinned meshes with baked bone matrices per frame, PBR or toon shading,
// the scene's key / fill / rim lights and background, orbit camera, play / scrub / turntable.
// Placeholders: __TITLE__, __SCENE_JSON__, __SCENE_BIN__ (base64), __TEXTURES__ (JSON array of data URIs).
#pragma once

static const char* kWebViewerHtml = R"HTMLX(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>__TITLE__</title>
<style>
  html, body { margin: 0; height: 100%; background: #1b1b1e; overflow: hidden; font: 13px/1.3 system-ui, -apple-system, "Segoe UI", sans-serif; color: #ddd; }
  canvas { display: block; width: 100%; height: 100%; touch-action: none; cursor: grab; }
  canvas:active { cursor: grabbing; }
  #bar { position: absolute; left: 12px; right: 12px; bottom: 12px; display: flex; gap: 10px; align-items: center;
         background: rgba(20,20,22,0.72); border-radius: 10px; padding: 8px 12px; backdrop-filter: blur(6px); }
  #bar button { background: #34343a; color: #eee; border: 0; border-radius: 6px; padding: 6px 10px; cursor: pointer; font: inherit; }
  #bar button:hover { background: #45454d; }
  #bar button.on { background: #ff9e1c; color: #1b1b1e; }
  #time { flex: 1; accent-color: #ff9e1c; }
  #frame { min-width: 64px; text-align: right; color: #aaa; font-variant-numeric: tabular-nums; }
  #brand { position: absolute; top: 12px; left: 14px; color: rgba(255,255,255,0.55); font-size: 12px; letter-spacing: 0.02em; }
  #brand b { color: rgba(255,255,255,0.85); font-weight: 600; }
  #help { position: absolute; top: 12px; right: 14px; color: rgba(255,255,255,0.45); font-size: 11px; text-align: right; }
  #err { position: absolute; inset: 0; display: none; align-items: center; justify-content: center; text-align: center; padding: 40px; color: #f88; }
  select { background: #34343a; color: #eee; border: 0; border-radius: 6px; padding: 5px 6px; font: inherit; }
  #info { position: absolute; top: 56px; left: 14px; max-width: 320px; max-height: calc(100% - 140px); overflow: auto; display: none;
          background: rgba(20,20,22,0.82); border-radius: 10px; padding: 12px 14px; backdrop-filter: blur(6px); }
  #info h4 { margin: 10px 0 4px; font-size: 11px; color: #999; text-transform: uppercase; letter-spacing: 0.06em; }
  #info .row { display: flex; justify-content: space-between; gap: 16px; color: #ccc; }
  #info .row b { color: #fff; font-weight: 600; font-variant-numeric: tabular-nums; }
  #info .tex { display: flex; flex-wrap: wrap; gap: 6px; }
  #info .tex img { width: 64px; height: 64px; object-fit: cover; border-radius: 4px; background: #333; cursor: zoom-in; }
</style>
</head>
<body>
<canvas id="c"></canvas>
<div id="brand"><b>__TITLE__</b><br>Made with Stager</div>
<div id="help">Drag: orbit &middot; Right / middle drag: pan &middot; Shift-drag: turn the lights &middot; Wheel / pinch: zoom &middot; Double-click: reset</div>
<div id="info"></div>
<div id="bar">
  <button id="play" title="Play / pause (Space)">Pause</button>
  <input id="time" type="range" min="0" max="1000" value="0" title="Scrub">
  <span id="frame"></span>
  <button id="spin" title="Turntable">Turntable</button>
  <select id="view" title="Inspect: what the surface is made of">
    <option value="0">Lit</option><option value="1">Albedo</option><option value="2">Normals</option>
    <option value="3">Roughness</option><option value="4">Metalness</option><option value="5">Ambient occlusion</option>
    <option value="6">UV checker</option><option value="7">Clay</option>
  </select>
  <button id="wire" title="Wireframe">Wire</button>
  <button id="infoBtn" title="Scene info: triangles, materials, textures">Info</button>
  <button id="full" title="Fullscreen">Fullscreen</button>
</div>
<div id="err"></div>
<script id="scene" type="application/json">__SCENE_JSON__</script>
<script id="bin" type="text/plain">__SCENE_BIN__</script>
<script id="tex" type="application/json">__TEXTURES__</script>
<script>
"use strict";
(function () {
const S = JSON.parse(document.getElementById('scene').textContent);
const TEX = JSON.parse(document.getElementById('tex').textContent);
const b64 = document.getElementById('bin').textContent.trim();
const raw = atob(b64);
const BIN = new Uint8Array(raw.length);
for (let i = 0; i < raw.length; i++) BIN[i] = raw.charCodeAt(i);
const buf = BIN.buffer;
const f32 = (o, n) => new Float32Array(buf, o, n);
const u32 = (o, n) => new Uint32Array(buf, o, n);
const u16 = (o, n) => new Uint16Array(buf, o, n);

const canvas = document.getElementById('c');
const gl = canvas.getContext('webgl2', { antialias: true, alpha: false, premultipliedAlpha: false });
const errBox = document.getElementById('err');
function fail(msg) { errBox.style.display = 'flex'; errBox.textContent = msg; throw new Error(msg); }
if (!gl) fail('This browser has no WebGL 2. Try a recent Chrome, Edge, Firefox or Safari.');

// ---------------------------------------------------------------- shaders
const VS = `#version 300 es
precision highp float; precision highp int; precision highp sampler2D;
layout(location=0) in vec3 aPos; layout(location=1) in vec3 aNrm; layout(location=2) in vec2 aUv;
layout(location=3) in uvec4 aBones; layout(location=4) in vec4 aW; layout(location=5) in vec4 aTan;
uniform sampler2D uPal; uniform int uFrame0, uFrame1; uniform float uBlend;
uniform mat4 uViewProj; uniform float uOutline;
out vec3 vPos; out vec3 vNrm; out vec2 vUv; out vec4 vTan;
mat4 bone(uint b, int f) {
  int x = int(b) * 3;
  vec4 r0 = texelFetch(uPal, ivec2(x, f), 0), r1 = texelFetch(uPal, ivec2(x + 1, f), 0), r2 = texelFetch(uPal, ivec2(x + 2, f), 0);
  return mat4(r0.x, r1.x, r2.x, 0.0, r0.y, r1.y, r2.y, 0.0, r0.z, r1.z, r2.z, 0.0, r0.w, r1.w, r2.w, 1.0);
}
mat4 skin(int f) {
  mat4 m = bone(aBones.x, f) * aW.x;
  if (aW.y > 0.0) m += bone(aBones.y, f) * aW.y;
  if (aW.z > 0.0) m += bone(aBones.z, f) * aW.z;
  if (aW.w > 0.0) m += bone(aBones.w, f) * aW.w;
  return m;
}
void main() {
  mat4 m = skin(uFrame0);
  if (uBlend > 0.0) m = m * (1.0 - uBlend) + skin(uFrame1) * uBlend;
  vec4 wp = m * vec4(aPos, 1.0);
  vec3 n = normalize(mat3(m) * aNrm);
  if (uOutline > 0.0) wp.xyz += n * uOutline;
  vPos = wp.xyz; vNrm = n; vUv = aUv; vTan = vec4(mat3(m) * aTan.xyz, aTan.w);
  gl_Position = uViewProj * wp;
}`;

const FS = `#version 300 es
precision highp float;
in vec3 vPos; in vec3 vNrm; in vec2 vUv; in vec4 vTan;
out vec4 oCol;
uniform vec4 uColor; uniform float uRough, uMetal, uSpec, uNormalStr, uCutout, uAlphaT, uEmis, uSheen, uCoat;
uniform vec3 uEmisCol, uSheenCol;
uniform int uHasTex, uHasNrm, uToon, uWire, uOutlinePass, uFlags, uView;
uniform float uAoStr, uBlendA;
uniform sampler2D uTex, uNrmTex, uOrmTex, uRoughTex, uMetalTex, uAoTex, uEmisTex, uOpacTex;
uniform vec3 uCam;
uniform vec3 uKeyDir, uKeyCol, uFillDir, uFillCol, uRimDir, uRimCol;
uniform vec3 uSky, uGround; uniform float uAmbient, uExposure;
uniform vec3 uToonShadow; uniform float uToonSoft;
uniform vec3 uOutlineCol;
const float PI = 3.14159265;
vec3 srgb2lin(vec3 c) { return pow(max(c, 0.0), vec3(2.2)); }
float D_GGX(float nh, float a) { float a2 = a * a; float d = nh * nh * (a2 - 1.0) + 1.0; return a2 / (PI * d * d + 1e-6); }
float G1(float x, float k) { return x / (x * (1.0 - k) + k); }
vec3 F_S(vec3 f0, float c) { return f0 + (1.0 - f0) * pow(1.0 - c, 5.0); }
vec3 direct(vec3 N, vec3 V, vec3 L, vec3 rad, vec3 albedo, float rough, float metal, vec3 f0, float spec) {
  float nl = max(dot(N, L), 0.0); if (nl <= 0.0) return vec3(0.0);
  vec3 H = normalize(V + L); float nv = max(dot(N, V), 1e-4), nh = max(dot(N, H), 0.0);
  float a = rough * rough, k = (rough + 1.0) * (rough + 1.0) / 8.0;
  vec3 F = F_S(f0, max(dot(V, H), 0.0));
  vec3 s = D_GGX(nh, a) * G1(nv, k) * G1(nl, k) * F / (4.0 * nv * nl + 1e-4) * spec;
  vec3 kd = (1.0 - F) * (1.0 - metal);
  return (kd * albedo / PI + s) * rad * nl * PI;
}
vec3 aces(vec3 x) { return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0); }
void main() {
  if (uOutlinePass == 1) { oCol = vec4(pow(uOutlineCol, vec3(1.0)), 1.0); return; }
  if (uWire == 1) { oCol = vec4(0.1, 0.1, 0.11, 1.0); return; }
  vec4 tex = uHasTex == 1 ? texture(uTex, vUv) : vec4(1.0);
  float alpha = uColor.a * tex.a;
  if ((uFlags & 128) != 0) alpha = uColor.a * texture(uOpacTex, vUv).r;
  if (uCutout > 0.5 && alpha < uAlphaT) discard;
  // same channel rules as Stager: ORM = R occlusion, G roughness, B metal; single maps read red
  float rough = uRough, metal = uMetal, ao = 1.0;
  if ((uFlags & 2) != 0) { vec3 orm = texture(uOrmTex, vUv).rgb; ao = orm.r; rough *= orm.g; metal *= orm.b; }
  if ((uFlags & 4) != 0) rough *= texture(uRoughTex, vUv).r;
  if ((uFlags & 8) != 0) metal *= texture(uMetalTex, vUv).r;
  if ((uFlags & 16) != 0) ao *= texture(uAoTex, vUv).r;
  ao = mix(1.0, ao, uAoStr);
  rough = clamp(rough, 0.04, 1.0); metal = clamp(metal, 0.0, 1.0);
  vec3 albedo = srgb2lin(uColor.rgb) * srgb2lin(tex.rgb);
  vec3 N = normalize(vNrm);
  if (!gl_FrontFacing) N = -N;
  if (uHasNrm == 1 && dot(vTan.xyz, vTan.xyz) > 1e-8) {
    vec3 T = normalize(vTan.xyz - N * dot(N, vTan.xyz));
    vec3 B = cross(N, T) * (vTan.w < 0.0 ? -1.0 : 1.0);
    vec3 nt = texture(uNrmTex, vUv).xyz * 2.0 - 1.0;
    if ((uFlags & 64) != 0) nt.y = -nt.y;
    nt.xy *= uNormalStr;
    N = normalize(T * nt.x + B * nt.y + N * max(nt.z, 0.05));
  }
  vec3 V = normalize(uCam - vPos);
  // Inspect modes (like Marmoset Viewer): show one ingredient of the material at a time
  if (uView == 1) { oCol = vec4(pow(albedo, vec3(1.0 / 2.2)), 1.0); return; }
  if (uView == 2) { oCol = vec4(N * 0.5 + 0.5, 1.0); return; }
  if (uView == 3) { oCol = vec4(vec3(rough), 1.0); return; }
  if (uView == 4) { oCol = vec4(vec3(metal), 1.0); return; }
  if (uView == 5) { oCol = vec4(vec3(ao), 1.0); return; }
  if (uView == 6) { vec2 c = floor(vUv * 16.0); float k = mod(c.x + c.y, 2.0); vec3 a = mix(vec3(0.85, 0.35, 0.25), vec3(0.95), k);
                    float d = max(dot(N, normalize(vec3(0.4, 0.8, 0.5))), 0.0) * 0.7 + 0.3; oCol = vec4(pow(a * d, vec3(1.0 / 2.2)), 1.0); return; }
  if (uView == 7) { albedo = vec3(0.75, 0.73, 0.7); rough = 0.55; metal = 0.0; }
  vec3 col;
  if (uToon == 1) {
    float ndl = dot(N, uKeyDir);
    float l = smoothstep(-uToonSoft, uToonSoft, ndl);
    col = mix(albedo * uToonShadow, albedo * uKeyCol, l);
    col += albedo * uFillCol * smoothstep(-uToonSoft, uToonSoft, dot(N, uFillDir)) * 0.35;
    float fres = 1.0 - max(dot(N, V), 0.0);
    col += uRimCol * smoothstep(0.62, 0.68, fres) * max(dot(N, uRimDir) * 0.5 + 0.5, 0.0);
    col += albedo * uSky * uAmbient * 0.15;
    col *= mix(1.0, ao, 0.5);
  } else {
    vec3 f0 = mix(vec3(0.04), albedo, metal);
    float spec = mix(uSpec, 1.0, metal);
    col  = direct(N, V, uKeyDir, uKeyCol, albedo, rough, metal, f0, spec);
    col += direct(N, V, uFillDir, uFillCol, albedo, rough, metal, f0, spec);
    col += direct(N, V, uRimDir, uRimCol, albedo, rough, metal, f0, spec);
    vec3 irr = mix(uGround, uSky, N.y * 0.5 + 0.5) * uAmbient;
    float nv = max(dot(N, V), 0.0);
    vec3 envF = f0 + (max(vec3(1.0 - rough), f0) - f0) * pow(1.0 - nv, 5.0);
    col += (1.0 - envF) * (1.0 - metal) * albedo * irr * ao;
    vec3 R = reflect(-V, N);
    vec3 env = mix(uGround * 0.5, uSky, smoothstep(-0.3, 0.5, R.y)) * uAmbient;
    col += envF * env * spec * (1.0 - rough * 0.6) * ao;
    if (uSheen > 0.0) col += srgb2lin(uSheenCol) * uSheen * pow(1.0 - nv, 4.0) * (irr + uKeyCol * 0.3);
    if (uCoat > 0.0) col += vec3(0.04) * uCoat * pow(1.0 - nv, 5.0) * env * 4.0;
  }
  vec3 emis = srgb2lin(uEmisCol);
  if ((uFlags & 32) != 0) emis *= srgb2lin(texture(uEmisTex, vUv).rgb);
  col += emis * uEmis;
  col *= uExposure;
  col = uToon == 1 ? clamp(col, 0.0, 1.0) : aces(col);
  oCol = vec4(pow(col, vec3(1.0 / 2.2)), uBlendA > 0.0 ? clamp(alpha * uBlendA, 0.0, 1.0) : 1.0);
}`;

const BG_VS = `#version 300 es
const vec2 P[3] = vec2[3](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
out vec2 vUv;
void main() { vUv = P[gl_VertexID] * 0.5 + 0.5; gl_Position = vec4(P[gl_VertexID], 0.999, 1.0); }`;
const BG_FS = `#version 300 es
precision highp float; in vec2 vUv; out vec4 o;
uniform vec3 uTop, uBottom; uniform float uVig;
void main() {
  vec3 c = mix(uBottom, uTop, smoothstep(0.0, 1.0, vUv.y));
  vec2 d = vUv - 0.5; c *= 1.0 - uVig * dot(d, d) * 1.6;
  o = vec4(c, 1.0);
}`;
// Soft contact shadow on the ground under the model
const SH_VS = `#version 300 es
layout(location=0) in vec2 aP; uniform mat4 uViewProj; uniform vec3 uC; uniform vec2 uR; out vec2 vL;
void main() { vL = aP; gl_Position = uViewProj * vec4(uC.x + aP.x * uR.x, uC.y, uC.z + aP.y * uR.y, 1.0); }`;
const SH_FS = `#version 300 es
precision highp float; in vec2 vL; out vec4 o; uniform float uA;
void main() { float r = length(vL); o = vec4(0.0, 0.0, 0.0, uA * (1.0 - smoothstep(0.2, 1.0, r))); }`;

function compile(vs, fs) {
  const p = gl.createProgram();
  for (const [type, src] of [[gl.VERTEX_SHADER, vs], [gl.FRAGMENT_SHADER, fs]]) {
    const s = gl.createShader(type); gl.shaderSource(s, src); gl.compileShader(s);
    if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) fail('Shader error: ' + gl.getShaderInfoLog(s));
    gl.attachShader(p, s);
  }
  gl.linkProgram(p);
  if (!gl.getProgramParameter(p, gl.LINK_STATUS)) fail('Shader link error: ' + gl.getProgramInfoLog(p));
  const u = {}; const n = gl.getProgramParameter(p, gl.ACTIVE_UNIFORMS);
  for (let i = 0; i < n; i++) { const name = gl.getActiveUniform(p, i).name; u[name] = gl.getUniformLocation(p, name); }
  return { p, u };
}
const prog = compile(VS, FS), bgProg = compile(BG_VS, BG_FS), shProg = compile(SH_VS, SH_FS);

// ---------------------------------------------------------------- textures
const whiteTex = gl.createTexture();
gl.bindTexture(gl.TEXTURE_2D, whiteTex);
gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, 1, 1, 0, gl.RGBA, gl.UNSIGNED_BYTE, new Uint8Array([255, 255, 255, 255]));
const textures = TEX.map((uri, i) => {
  const t = gl.createTexture();
  gl.bindTexture(gl.TEXTURE_2D, t);
  gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, 1, 1, 0, gl.RGBA, gl.UNSIGNED_BYTE, new Uint8Array([255, 255, 255, 255]));
  const img = new Image();
  img.onload = () => {
    gl.bindTexture(gl.TEXTURE_2D, t);
    gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL, false);
    gl.pixelStorei(gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL, false);
    gl.pixelStorei(gl.UNPACK_COLORSPACE_CONVERSION_WEBGL, gl.NONE);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, img);
    gl.generateMipmap(gl.TEXTURE_2D);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR_MIPMAP_LINEAR);
    const an = gl.getExtension('EXT_texture_filter_anisotropic');
    if (an) gl.texParameterf(gl.TEXTURE_2D, an.TEXTURE_MAX_ANISOTROPY_EXT, 8);
    dirty = true;
  };
  img.src = uri;
  return t;
});

// ---------------------------------------------------------------- meshes
const meshes = S.meshes.map(m => {
  const vao = gl.createVertexArray(); gl.bindVertexArray(vao);
  const attr = (loc, data, size, type, integer) => {
    const b = gl.createBuffer(); gl.bindBuffer(gl.ARRAY_BUFFER, b); gl.bufferData(gl.ARRAY_BUFFER, data, gl.STATIC_DRAW);
    gl.enableVertexAttribArray(loc);
    if (integer) gl.vertexAttribIPointer(loc, size, type, 0, 0); else gl.vertexAttribPointer(loc, size, type, false, 0, 0);
  };
  const n = m.vcount;
  attr(0, f32(m.pos, n * 3), 3, gl.FLOAT);
  attr(1, f32(m.nrm, n * 3), 3, gl.FLOAT);
  attr(2, f32(m.uv, n * 2), 2, gl.FLOAT);
  attr(3, u16(m.bones, n * 4), 4, gl.UNSIGNED_SHORT, true);
  attr(4, f32(m.weights, n * 4), 4, gl.FLOAT);
  attr(5, f32(m.tan, n * 4), 4, gl.FLOAT);
  const ib = gl.createBuffer(); gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, ib); gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, u32(m.idx, m.icount), gl.STATIC_DRAW);
  let wire = null, wireCount = 0;
  if (m.wcount > 0) {
    wire = gl.createBuffer(); gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, wire); gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, u32(m.wire, m.wcount), gl.STATIC_DRAW);
    wireCount = m.wcount;
    gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, ib);
  }
  gl.bindVertexArray(null);
  // Bone matrices: a float texture, one row per frame, 3 texels (rows of the matrix) per bone
  const pal = gl.createTexture(); gl.bindTexture(gl.TEXTURE_2D, pal);
  gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA32F, m.nbones * 3, S.frames, 0, gl.RGBA, gl.FLOAT, f32(m.pal, m.nbones * 12 * S.frames));
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST); gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
  return { vao, ib, wire, wireCount, pal, parts: m.parts, outline: m.outline };
});

const shadowVao = gl.createVertexArray(); gl.bindVertexArray(shadowVao);
{ const b = gl.createBuffer(); gl.bindBuffer(gl.ARRAY_BUFFER, b);
  gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1, -1, 1, -1, 1, 1, -1, -1, 1, 1, -1, 1]), gl.STATIC_DRAW);
  gl.enableVertexAttribArray(0); gl.vertexAttribPointer(0, 2, gl.FLOAT, false, 0, 0); }
gl.bindVertexArray(null);
const bgVao = gl.createVertexArray();

// ---------------------------------------------------------------- camera
const cam0 = Object.assign({}, S.camera);
let cam = Object.assign({}, S.camera);
function persp(fovy, aspect, n, f) { const t = 1 / Math.tan(fovy / 2); return [t / aspect, 0, 0, 0, 0, t, 0, 0, 0, 0, (f + n) / (n - f), -1, 0, 0, 2 * f * n / (n - f), 0]; }
function lookAt(e, c, up) {
  let z = [e[0] - c[0], e[1] - c[1], e[2] - c[2]]; let l = Math.hypot(...z); z = z.map(v => v / l);
  let x = [up[1] * z[2] - up[2] * z[1], up[2] * z[0] - up[0] * z[2], up[0] * z[1] - up[1] * z[0]]; l = Math.hypot(...x); x = x.map(v => v / l);
  const y = [z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]];
  return [x[0], y[0], z[0], 0, x[1], y[1], z[1], 0, x[2], y[2], z[2], 0,
          -(x[0] * e[0] + x[1] * e[1] + x[2] * e[2]), -(y[0] * e[0] + y[1] * e[1] + y[2] * e[2]), -(z[0] * e[0] + z[1] * e[1] + z[2] * e[2]), 1];
}
function mul(a, b) { const o = new Array(16); for (let c = 0; c < 4; c++) for (let r = 0; r < 4; r++) { let s = 0; for (let k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k]; o[c * 4 + r] = s; } return o; }
function eye() {
  const y = cam.yaw * Math.PI / 180, p = cam.pitch * Math.PI / 180;
  return [cam.target[0] + Math.cos(p) * Math.sin(y) * cam.distance, cam.target[1] + Math.sin(p) * cam.distance, cam.target[2] + Math.cos(p) * Math.cos(y) * cam.distance];
}

// ---------------------------------------------------------------- input
let dragging = 0, lastX = 0, lastY = 0, dirty = true;
const pointers = new Map(); let pinch = 0;
canvas.addEventListener('contextmenu', e => e.preventDefault());
canvas.addEventListener('pointerdown', e => {
  canvas.setPointerCapture(e.pointerId); pointers.set(e.pointerId, [e.clientX, e.clientY]);
  dragging = e.shiftKey && e.button === 0 ? 3 : (e.button === 2 || e.button === 1) ? 2 : 1; lastX = e.clientX; lastY = e.clientY;
  if (pointers.size === 2) { const p = [...pointers.values()]; pinch = Math.hypot(p[0][0] - p[1][0], p[0][1] - p[1][1]); }
});
canvas.addEventListener('pointermove', e => {
  if (!pointers.has(e.pointerId)) return;
  pointers.set(e.pointerId, [e.clientX, e.clientY]);
  if (pointers.size === 2) {
    const p = [...pointers.values()]; const d = Math.hypot(p[0][0] - p[1][0], p[0][1] - p[1][1]);
    if (pinch > 0) cam.distance *= pinch / d; pinch = d; dirty = true; return;
  }
  const dx = e.clientX - lastX, dy = e.clientY - lastY; lastX = e.clientX; lastY = e.clientY;
  if (dragging === 1) { cam.yaw -= dx * 0.3; cam.pitch = Math.max(-89, Math.min(89, cam.pitch + dy * 0.3)); }
  else if (dragging === 3) { lightYaw += dx * 0.5; }
  else if (dragging === 2) {
    const y = cam.yaw * Math.PI / 180, p = cam.pitch * Math.PI / 180;
    const right = [Math.cos(y), 0, -Math.sin(y)];
    const fwd = [-Math.cos(p) * Math.sin(y), -Math.sin(p), -Math.cos(p) * Math.cos(y)];
    const up = [right[1] * fwd[2] - right[2] * fwd[1], right[2] * fwd[0] - right[0] * fwd[2], right[0] * fwd[1] - right[1] * fwd[0]];
    const k = cam.distance * 2 * Math.tan(cam.fov / 2) / canvas.clientHeight;
    for (let i = 0; i < 3; i++) cam.target[i] += right[i] * -dx * k + up[i] * dy * k;
  }
  dirty = true;
});
const up = e => { pointers.delete(e.pointerId); if (pointers.size < 2) pinch = 0; if (pointers.size === 0) dragging = 0; };
canvas.addEventListener('pointerup', up); canvas.addEventListener('pointercancel', up);
canvas.addEventListener('wheel', e => { e.preventDefault(); cam.distance *= Math.pow(1.0015, e.deltaY); dirty = true; }, { passive: false });
canvas.addEventListener('dblclick', () => { cam = Object.assign({}, cam0); cam.target = cam0.target.slice(); dirty = true; });

// ---------------------------------------------------------------- playback UI
let playing = S.frames > 1, time = 0, spin = false, spinAngle = 0, wire = false;
const playBtn = document.getElementById('play'), slider = document.getElementById('time'), frameLbl = document.getElementById('frame');
const dur = Math.max(1, S.frames - 1) / S.fps;
if (S.frames <= 1) { playBtn.style.display = 'none'; slider.style.display = 'none'; }
playBtn.onclick = () => { playing = !playing; playBtn.textContent = playing ? 'Pause' : 'Play'; };
slider.oninput = () => { time = slider.value / 1000 * dur; playing = false; playBtn.textContent = 'Play'; dirty = true; };
document.getElementById('spin').onclick = e => { spin = !spin; e.target.classList.toggle('on', spin); };
document.getElementById('wire').onclick = e => { wire = !wire; e.target.classList.toggle('on', wire); dirty = true; };
let viewMode = 0;
document.getElementById('view').onchange = e => { viewMode = parseInt(e.target.value, 10) || 0; dirty = true; };
{   // Info panel
  const box = document.getElementById('info');
  let tris = 0, verts = 0;
  for (const m of S.meshes) { tris += m.icount / 3; verts += m.vcount; }
  const fmt = n => Math.round(n).toLocaleString();
  let h = '<div class="row"><span>Triangles</span><b>' + fmt(tris) + '</b></div>' +
          '<div class="row"><span>Vertices</span><b>' + fmt(verts) + '</b></div>' +
          '<div class="row"><span>Meshes</span><b>' + S.meshes.length + '</b></div>' +
          '<div class="row"><span>Frames</span><b>' + S.frames + ' @ ' + S.fps + ' fps</b></div>';
  const used = new Set();
  for (const m of S.meshes) for (const p of m.parts) used.add(p.mat);
  h += '<h4>Materials</h4>';
  for (const i of used) { const mt = S.materials[i]; if (mt) h += '<div class="row"><span>' + (mt.name || ('Material ' + i)).replace(/</g, '&lt;') + '</span></div>'; }
  if (TEX.length) {
    h += '<h4>Textures (' + TEX.length + ')</h4><div class="tex">';
    for (const t of TEX) h += '<img src="' + t + '" onclick="window.open().document.write(\'<body style=margin:0;background:#111><img src=&quot;' + t + '&quot; style=max-width:100%>\')">';
    h += '</div>';
  }
  box.innerHTML = h;
  document.getElementById('infoBtn').onclick = e => { const on = box.style.display !== 'block'; box.style.display = on ? 'block' : 'none'; e.target.classList.toggle('on', on); };
}
document.getElementById('full').onclick = () => { if (document.fullscreenElement) document.exitFullscreen(); else document.documentElement.requestFullscreen(); };
window.addEventListener('keydown', e => { if (e.code === 'Space') { e.preventDefault(); playBtn.onclick(); } });

// ---------------------------------------------------------------- draw
const L = S.lights;
let lightYaw = 0;   // Shift-drag turns the lights around the model
function setLight(name, l) {
  const a = lightYaw * Math.PI / 180, c = Math.cos(a), s = Math.sin(a);
  gl.uniform3fv(prog.u['u' + name + 'Dir'], [l.dir[0] * c + l.dir[2] * s, l.dir[1], -l.dir[0] * s + l.dir[2] * c]);
  gl.uniform3fv(prog.u['u' + name + 'Col'], l.col.map(c => Math.pow(c, 2.2) * l.intensity));
}
let last = performance.now();
function frame(now) {
  const dt = Math.min(0.1, (now - last) / 1000); last = now;
  if (playing && S.frames > 1) { time = (time + dt) % dur; dirty = true; }
  if (spin) { cam.yaw += dt * 30; dirty = true; }
  if (canvas.width !== canvas.clientWidth * devicePixelRatio || canvas.height !== canvas.clientHeight * devicePixelRatio) {
    canvas.width = canvas.clientWidth * devicePixelRatio; canvas.height = canvas.clientHeight * devicePixelRatio; dirty = true;
  }
  if (dirty) { draw(); dirty = false; }
  requestAnimationFrame(frame);
}
function draw() {
  gl.viewport(0, 0, canvas.width, canvas.height);
  gl.clearColor(0, 0, 0, 1); gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
  // background
  gl.disable(gl.DEPTH_TEST);
  gl.useProgram(bgProg.p);
  gl.uniform3fv(bgProg.u.uTop, S.bgTop); gl.uniform3fv(bgProg.u.uBottom, S.bgBottom); gl.uniform1f(bgProg.u.uVig, S.vignette);
  gl.bindVertexArray(bgVao); gl.drawArrays(gl.TRIANGLES, 0, 3);
  gl.enable(gl.DEPTH_TEST); gl.depthFunc(gl.LEQUAL);

  const e = eye();
  const proj = persp(cam.fov, canvas.width / canvas.height, cam.distance * 0.01, cam.distance + S.radius * 20);
  const vp = mul(proj, lookAt(e, cam.target, [0, 1, 0]));
  const fpos = time * S.fps;
  const f0 = Math.min(S.frames - 1, Math.floor(fpos)), f1 = Math.min(S.frames - 1, f0 + 1), blend = fpos - f0;
  if (S.frames > 1) { slider.value = Math.round(time / dur * 1000); frameLbl.textContent = (S.firstFrame + f0) + ' / ' + (S.firstFrame + S.frames - 1); }

  // contact shadow
  gl.useProgram(shProg.p); gl.enable(gl.BLEND); gl.blendFunc(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA); gl.depthMask(false);
  gl.uniformMatrix4fv(shProg.u.uViewProj, false, vp);
  gl.uniform3fv(shProg.u.uC, [S.center[0], S.groundY + 0.001, S.center[2]]);
  gl.uniform2fv(shProg.u.uR, [S.radius * 0.55, S.radius * 0.55]);
  gl.uniform1f(shProg.u.uA, S.shadowOpacity * 0.55);
  gl.bindVertexArray(shadowVao); gl.drawArrays(gl.TRIANGLES, 0, 6);
  gl.disable(gl.BLEND); gl.depthMask(true);

  gl.useProgram(prog.p);
  gl.uniformMatrix4fv(prog.u.uViewProj, false, vp);
  gl.uniform3fv(prog.u.uCam, e);
  // lights turn with the camera when the scene says so
  const lf = S.lightsFollowCamera ? (cam.yaw - cam0.yaw) * Math.PI / 180 : 0;
  const rot = d => [d[0] * Math.cos(lf) + d[2] * Math.sin(lf), d[1], -d[0] * Math.sin(lf) + d[2] * Math.cos(lf)];
  for (const n of ['Key', 'Fill', 'Rim']) { const l = L[n.toLowerCase()]; setLight(n, { dir: rot(l.dir), col: l.col, intensity: l.intensity }); }
  gl.uniform3fv(prog.u.uSky, S.sky.map(c => Math.pow(c, 2.2))); gl.uniform3fv(prog.u.uGround, S.ground.map(c => Math.pow(c, 2.2)));
  gl.uniform1f(prog.u.uAmbient, S.ambient); gl.uniform1f(prog.u.uExposure, S.exposure);
  gl.uniform1i(prog.u.uToon, S.toon ? 1 : 0); gl.uniform3fv(prog.u.uToonShadow, S.toonShadow); gl.uniform1f(prog.u.uToonSoft, S.toonSoft);
  gl.uniform3fv(prog.u.uOutlineCol, S.outline.color);
  gl.uniform1i(prog.u.uFrame0, f0); gl.uniform1i(prog.u.uFrame1, f1); gl.uniform1f(prog.u.uBlend, f1 > f0 ? blend : 0);
  gl.uniform1i(prog.u.uPal, 0); gl.uniform1i(prog.u.uTex, 1); gl.uniform1i(prog.u.uNrmTex, 2);
  gl.uniform1i(prog.u.uOrmTex, 3); gl.uniform1i(prog.u.uRoughTex, 4); gl.uniform1i(prog.u.uMetalTex, 5);
  gl.uniform1i(prog.u.uAoTex, 6); gl.uniform1i(prog.u.uEmisTex, 7); gl.uniform1i(prog.u.uOpacTex, 8);
  gl.uniform1i(prog.u.uWire, 0); gl.uniform1i(prog.u.uOutlinePass, 0); gl.uniform1f(prog.u.uOutline, 0);
  gl.uniform1i(prog.u.uView, viewMode);

  for (const phase of [0, 1]) for (const m of meshes) {   // every solid part first, then see-through ones
    gl.bindVertexArray(m.vao);
    gl.activeTexture(gl.TEXTURE0); gl.bindTexture(gl.TEXTURE_2D, m.pal);
    for (const pass of (phase === 0 ? [0] : [1, 2])) for (const p of m.parts) {
      const mat = S.materials[p.mat];
      const see = (mat.opacity === undefined ? 1 : mat.opacity) < 0.999;
      if (see !== (pass > 0)) continue;   // solid first, then see-through: inside faces, then outside
      if (see) { gl.enable(gl.BLEND); gl.blendFunc(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA); gl.depthMask(false); gl.enable(gl.CULL_FACE); gl.cullFace(pass === 1 ? gl.FRONT : gl.BACK); }
      gl.uniform1f(prog.u.uBlendA, see ? mat.opacity : 0);
      gl.frontFace(gl.CCW);
      gl.uniform4fv(prog.u.uColor, mat.color);
      gl.uniform1f(prog.u.uRough, mat.rough); gl.uniform1f(prog.u.uMetal, mat.metal); gl.uniform1f(prog.u.uSpec, mat.spec);
      gl.uniform1f(prog.u.uNormalStr, mat.normalStrength); gl.uniform1f(prog.u.uCutout, mat.cutout ? 1 : 0); gl.uniform1f(prog.u.uAlphaT, mat.alphaThreshold);
      gl.uniform1f(prog.u.uEmis, mat.emissiveStrength); gl.uniform3fv(prog.u.uEmisCol, mat.emissive);
      gl.uniform1f(prog.u.uSheen, mat.sheen); gl.uniform3fv(prog.u.uSheenCol, mat.sheenColor); gl.uniform1f(prog.u.uCoat, mat.coat);
      gl.uniform1i(prog.u.uHasTex, mat.tex >= 0 ? 1 : 0); gl.uniform1i(prog.u.uHasNrm, mat.nrm >= 0 ? 1 : 0);
      const slots = [mat.tex, mat.nrm, mat.orm, mat.roughTex, mat.metalTex, mat.aoTex, mat.emisTex, mat.opacTex];
      const bits = [0, 0, 2, 4, 8, 16, 32, 128];
      let flags = mat.flipY ? 64 : 0;
      for (let k = 0; k < 8; k++) {
        const t = slots[k] === undefined ? -1 : slots[k];
        if (t >= 0) flags |= bits[k];
        gl.activeTexture(gl.TEXTURE1 + k); gl.bindTexture(gl.TEXTURE_2D, t >= 0 ? textures[t] : whiteTex);
      }
      gl.uniform1i(prog.u.uFlags, flags); gl.uniform1f(prog.u.uAoStr, mat.aoStrength === undefined ? 1 : mat.aoStrength);
      if (!see) { if (mat.doubleSided) gl.disable(gl.CULL_FACE); else { gl.enable(gl.CULL_FACE); gl.cullFace(gl.BACK); } }
      gl.drawElements(gl.TRIANGLES, p.count, gl.UNSIGNED_INT, p.start * 4);
      if (see) { gl.disable(gl.BLEND); gl.depthMask(true); }
    }
    // ink outline (inverted hull) for toon scenes
    if (phase === 0 && S.outline.on && m.outline) {
      gl.enable(gl.CULL_FACE); gl.cullFace(gl.FRONT);
      gl.uniform1i(prog.u.uOutlinePass, 1);
      gl.uniform1f(prog.u.uOutline, S.outline.width * cam.distance * 0.0012);
      for (const p of m.parts) if (!S.materials[p.mat].cutout) gl.drawElements(gl.TRIANGLES, p.count, gl.UNSIGNED_INT, p.start * 4);
      gl.uniform1i(prog.u.uOutlinePass, 0); gl.uniform1f(prog.u.uOutline, 0); gl.cullFace(gl.BACK);
    }
    if (phase === 0 && wire && m.wire) {
      gl.uniform1i(prog.u.uWire, 1);
      gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, m.wire);
      gl.drawElements(gl.LINES, m.wireCount, gl.UNSIGNED_INT, 0);
      gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, m.ib);
      gl.uniform1i(prog.u.uWire, 0);
    }
  }
  gl.bindVertexArray(null);
}
requestAnimationFrame(frame);
})();
</script>
</body>
</html>
)HTMLX";
