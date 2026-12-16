#include <cstring>
// Undo / redo snapshots and the serialisation shared with scene files.
#include "StagerApp.h"

void visitMaterial(Archive& ar, Material& m) {
    ar.str(m.name);
    ar.pod(m.baseColor); ar.pod(m.roughness); ar.pod(m.metallic); ar.pod(m.specular); ar.pod(m.texture); ar.pod(m.tex);
    ar.pod(m.useTexture); ar.pod(m.alphaCutout); ar.pod(m.doubleSided); ar.pod(m.normalStrength); ar.pod(m.normalFlipY);
    ar.pod(m.aoStrength); ar.pod(m.emissive); ar.pod(m.emissiveStrength); ar.pod(m.coat); ar.pod(m.coatRoughness);
    ar.pod(m.subsurface); ar.pod(m.subsurfaceColor); ar.pod(m.subsurfaceRadius);
    ar.pod(m.shading); ar.pod(m.hairShift); ar.pod(m.hairShift2); ar.pod(m.hairSecondary); ar.pod(m.hairDirection);
    ar.pod(m.shStrands); ar.pod(m.shGroove); ar.pod(m.shShine); ar.pod(m.shShineSharp); ar.pod(m.shShineColor);
    ar.pod(m.shCut); ar.pod(m.shCutVariation); ar.pod(m.shCutPointy); ar.pod(m.shGradient); ar.pod(m.shRootColor);
    ar.pod(m.shTipColor); ar.pod(m.shGradientPos); ar.pod(m.shGradientSoft); ar.pod(m.shColorVariation); ar.pod(m.shFlipV);
    ar.pod(m.preset); ar.pod(m.fresnel); ar.pod(m.fresnelColor); ar.pod(m.fresnelPower); ar.pod(m.alphaThreshold); ar.pod(m.alphaToCoverage);
    ar.pod(m.sheen); ar.pod(m.sheenColor); ar.pod(m.sheenRoughness); ar.pod(m.thinFilm); ar.pod(m.thinFilmThickness); ar.pod(m.thinFilmIOR);
    ar.pod(m.anisoAngle); ar.pod(m.opacity); ar.pod(m.emitLight);
    ar.pod(m.translucency); ar.pod(m.translucencyColor); ar.pod(m.translucencyDepth);
    }

static void visitState(App& app, Archive& ar) {
    ar.pod(app.modelXform);
    uint32_t meshCount = (uint32_t)app.scene.meshes.size();
    ar.pod(meshCount);
    if (meshCount > app.scene.meshes.size()) return;
    // An older step with fewer meshes (before shapes / props were added): the newer ones weren't there yet
    if (ar.load) for (size_t i = meshCount; i < app.scene.meshes.size(); i++) { app.scene.meshes[i].deleted = true; app.scene.meshes[i].visible = false; }
    ar.pod(app.turntablePivot);
    for (uint32_t mi = 0; mi < meshCount; mi++) {
        Mesh& m = app.scene.meshes[mi];
        ar.pod(m.userXform); ar.pod(m.visible); ar.pod(m.deleted); ar.pod(m.locked); ar.pod(m.pivotOffset); ar.pod(m.subdivLevel); ar.pod(m.subdivMode);
        ar.vec(m.attachKeys, [&](Mesh::AttachKey& k) { ar.pod(k.frame); ar.pod(k.node); ar.pod(k.offset); });
        if (ar.load) m.attachValid = false;
        ar.pod(m.outlineMode); ar.pod(m.outlineColor); ar.pod(m.outlineWidth);
        uint32_t np = (uint32_t)m.parts.size();
        ar.pod(np);
        for (uint32_t k = 0; k < np; k++) { int mat = k < m.parts.size() ? m.parts[k].material : 0; ar.pod(mat); if (ar.load && k < m.parts.size()) m.parts[k].material = mat; }
    }
    {
        uint32_t n = (uint32_t)app.scene.materials.size();
        ar.pod(n);
        if (ar.load && n > app.scene.materials.size()) app.scene.materials.resize(n);
        for (uint32_t i = 0; i < n; i++) visitMaterial(ar, app.scene.materials[i]);
    }
    ar.pod(app.settings);
    ar.pod(app.physics.settings);
    {
        uint32_t n = (uint32_t)app.physics.clothMeshes.size();
        ar.pod(n);
        if (ar.load && n > app.physics.clothMeshes.size()) app.physics.clothMeshes.resize(n);
        for (uint32_t i = 0; i < n; i++) ar.pod(app.physics.clothMeshes[i]);
    }
    {
        // wiggle (1.1)
        uint32_t tag = ar.load ? 0u : 0x4C474957u;
        ar.pod(tag);
        if (!ar.load || tag == 0x4C474957u) {
            uint32_t n = (uint32_t)app.physics.wiggleMeshes.size();
            ar.pod(n);
            if (ar.load) { if (n > 100000) n = 0; app.physics.wiggleMeshes.resize(std::max<size_t>(n, app.physics.clothMeshes.size())); }
            for (uint32_t i = 0; i < n; i++) ar.pod(app.physics.wiggleMeshes[i]);
        } else { ar.pos -= sizeof(tag); app.physics.wiggleMeshes.assign(app.physics.clothMeshes.size(), WiggleSettings()); }
    }
    {
        // the timeline's length (1.1)
        uint32_t tag = ar.load ? 0u : 0x444E4541u;
        ar.pod(tag);
        if (!ar.load || tag == 0x444E4541u) ar.pod(app.animEnd);
        else { ar.pos -= sizeof(tag); app.animEnd = 120; }
    }
    ar.vec(app.snapshots, [&](App::Snapshot& s) {
        ar.str(s.name); ar.ref(s.data); ar.pod(s.root); ar.pod(s.center); ar.pod(s.bmin); ar.pod(s.bmax); ar.pod(s.visible);
    });
    ar.vec(app.colliders, [&](App::Collider& c) {
        ar.str(c.name); ar.pod(c.shape); ar.pod(c.xform); ar.pod(c.radius); ar.pod(c.halfLength);
        ar.pod(c.linkedMesh); ar.pod(c.localCenter); ar.pod(c.enabled);
    });
    ar.vec(app.userCameras, [&](App::UserCamera& c) { ar.str(c.name); ar.pod(c.orbit); });
    ar.vec(app.groups, [&](App::Group& g) { ar.str(g.name); ar.pod(g.kind); ar.pod(g.open); ar.vec(g.members, [&](int& m) { ar.pod(m); }); });
    {
        auto seq = [&](Scene& sc) {
            ar.pod(sc.sequenceOn);
            ar.vec(sc.sequence, [&](Scene::SeqItem& it) { ar.pod(it.clip); ar.pod(it.trimIn); ar.pod(it.trimOut); ar.pod(it.blend); ar.pod(it.speed); ar.pod(it.loops); ar.pod(it.matchRoot); });
        };
        seq(app.scene);
        uint32_t n = (uint32_t)app.scene.extras.size();
        ar.pod(n);
        for (uint32_t i = 0; i < n; i++) {
            if (i < app.scene.extras.size() && app.scene.extras[i].scene) seq(*app.scene.extras[i].scene);
            else { Scene dummy; seq(dummy); }
        }
    }
    {
        uint32_t n = (uint32_t)app.scene.extras.size();
        ar.pod(n);
        for (uint32_t i = 0; i < n; i++) {
            Mat4 x = i < app.scene.extras.size() ? app.scene.extras[i].xform : Mat4::identity();
            bool removed = i < app.scene.extras.size() ? app.scene.extras[i].removed : false;
            ar.pod(x); ar.pod(removed);
            if (ar.load && i < app.scene.extras.size()) { app.scene.extras[i].xform = x; app.scene.extras[i].removed = removed; }
        }
    }
    {
        // this, so their clips get laid out one after another as before.
        uint32_t tag = ar.load ? 0u : 0x32514553u;
        ar.pod(tag);
        auto seq2 = [&](Scene& sc) {
            ar.pod(sc.sequenceRange);
            uint32_t n = (uint32_t)sc.sequence.size();
            ar.pod(n);
            for (uint32_t i = 0; i < n; i++) { double st = i < sc.sequence.size() ? sc.sequence[i].start : -1; ar.pod(st); if (ar.load && i < sc.sequence.size()) sc.sequence[i].start = st; }
        };
        auto legacy = [](Scene& sc) { sc.sequenceRange = 0; for (auto& it : sc.sequence) it.start = -1; };
        if (ar.load && tag != 0x32514553u) {
            legacy(app.scene);
            for (auto& e : app.scene.extras) if (e.scene) legacy(*e.scene);
        } else {
            seq2(app.scene);
            uint32_t n = (uint32_t)app.scene.extras.size();
            ar.pod(n);
            for (uint32_t i = 0; i < n; i++) {
                if (i < app.scene.extras.size() && app.scene.extras[i].scene) seq2(*app.scene.extras[i].scene);
                else { Scene dummy; seq2(dummy); }
            }
        }
    }
    {
        uint32_t tag = ar.load ? 0u : 0x3259454Bu;
        ar.pod(tag);
        if (ar.load && tag == 0x3159454Bu) {
            ar.pod(app.autoKey);
            uint32_t n = 0; ar.pod(n);
            CurveSet cs;
            for (uint32_t i = 0; i < n; i++) {
                std::string id; std::vector<KeyV1> old;
                ar.str(id);
                ar.vec(old, [&](KeyV1& k) { ar.pod(k); });
                Curve& c = cs[id];
                for (const KeyV1& o : old) { Key k; k.t = o.t; k.v = o.v; k.tangent = o.tangent; k.inSlope = o.inSlope; k.outSlope = o.outSlope; c.keys.push_back(k); }
                c.update();
            }
            app.curves.swap(cs);
        } else if (ar.load && tag != 0x3259454Bu) app.curves.clear();
        else {
            ar.pod(app.autoKey);
            uint32_t n = (uint32_t)app.curves.size();
            ar.pod(n);
            if (ar.load) {
                CurveSet cs;
                for (uint32_t i = 0; i < n; i++) {
                    std::string id; std::vector<Key> keys; bool weighted = false;
                    ar.str(id);
                    ar.pod(weighted);
                    ar.vec(keys, [&](Key& k) { ar.pod(k); });
                    if (!id.empty() && !keys.empty()) { cs[id].keys = keys; cs[id].weighted = weighted; cs[id].update(); }
                }
                app.curves.swap(cs);
            } else
                for (auto& kv : app.curves) { std::string id = kv.first; ar.str(id); ar.pod(kv.second.weighted); ar.vec(kv.second.keys, [&](Key& k) { ar.pod(k); }); }
        }
        if (ar.load) { g_keyDirty = true; g_keyApplied.clear(); g_keyAppliedM.clear(); updateKeyRange(app); }
    }
    {
        uint32_t tag = ar.load ? 0u : 0x31474952u;
        ar.pod(tag);
        if (!ar.load || tag == 0x31474952u) {
            ar.pod(g_rig.on); ar.pod(g_rig.show);
            uint32_t n = (uint32_t)g_rig.controls.size(); ar.pod(n);
            if (ar.load) { if (n > 100000) n = 0; g_rig.controls.resize(n); }
            for (uint32_t i = 0; i < n; i++) ar.pod(g_rig.controls[i]);
            if (ar.load && g_rig.sel >= (int)g_rig.controls.size()) g_rig.sel = -1;
        } else if (ar.load) { g_rig.controls.clear(); rigExtrasClear(); g_rig.sel = -1; }
    }
    {
        uint32_t tag = ar.load ? 0u : 0x31474152u;
        ar.pod(tag);
        if (!ar.load || tag == 0x31474152u) {
            uint32_t n = (uint32_t)app.physics.bodyEdits.size(); ar.pod(n);
            if (ar.load) {
                std::map<std::pair<int, int>, Physics::BodyEdit> m;
                for (uint32_t i = 0; i < n && i < 100000; i++) { int ka = 0, kb = 0; Physics::BodyEdit e; ar.pod(ka); ar.pod(kb); ar.pod(e); m[{ ka, kb }] = e; }
                app.physics.bodyEdits = m; app.physics.applyBodyEdits();
            } else for (auto& kv : app.physics.bodyEdits) { int ka = kv.first.first, kb = kv.first.second; Physics::BodyEdit e = kv.second; ar.pod(ka); ar.pod(kb); ar.pod(e); }
            bool on = g_rd.on; int sf = g_rd.startFrame; bool sc2 = g_rd.selfCollision; float d = g_rd.damping, ls = g_rd.limitScale;
            ar.pod(on); ar.pod(sf); ar.pod(sc2); ar.pod(d); ar.pod(ls);
            uint32_t nj = (uint32_t)g_rd.joints.size(); ar.pod(nj);
            std::vector<RagdollJoint> js = g_rd.joints;
            if (ar.load) js.resize(std::min<uint32_t>(nj, 10000));
            for (uint32_t i = 0; i < nj && i < js.size(); i++) ar.pod(js[i]);
            if (ar.load) {
                bool changed = on != g_rd.on || sf != g_rd.startFrame || sc2 != g_rd.selfCollision || d != g_rd.damping || ls != g_rd.limitScale || js.size() != g_rd.joints.size();
                for (size_t i = 0; !changed && i < js.size(); i++) changed = std::memcmp(&js[i], &g_rd.joints[i], sizeof(RagdollJoint)) != 0;
                if (changed) { g_rd.on = on; g_rd.startFrame = sf; g_rd.selfCollision = sc2; g_rd.damping = d; g_rd.limitScale = ls; g_rd.joints = js; g_rd.cache.clear(); }
            }
        }
    }
    {
        uint32_t tag = ar.load ? 0u : 0x31534C47u;
        ar.pod(tag);
        if (!ar.load || tag == 0x31534C47u) {
            uint32_t n = (uint32_t)app.scene.materials.size(); ar.pod(n);
            for (uint32_t i = 0; i < n; i++) {
                Material tmp; Material& m = i < app.scene.materials.size() ? app.scene.materials[i] : tmp;
                ar.pod(m.transmission); ar.pod(m.ior); ar.pod(m.dispersion); ar.pod(m.glassTint);
            }
        }
    }
    {
        // denoiser settings (1.1)
        uint32_t tag = ar.load ? 0u : 0x534E4544u;
        ar.pod(tag);
        if (!ar.load || tag == 0x534E4544u) { ar.pod(app.renderer.rtDenoise); ar.pod(app.renderer.rtDenoiseQuality); ar.pod(app.renderer.rtDenoiseStrength); }
        else if (ar.load) ar.pos -= sizeof(tag);
    }
    {
        // thin glass (1.1)
        uint32_t tag = ar.load ? 0u : 0x4E494854u;
        ar.pod(tag);
        if (!ar.load || tag == 0x4E494854u) {
            uint32_t n = (uint32_t)app.scene.materials.size(); ar.pod(n);
            for (uint32_t i = 0; i < n; i++) { bool t = i < app.scene.materials.size() && app.scene.materials[i].thinGlass; ar.pod(t); if (ar.load && i < app.scene.materials.size()) app.scene.materials[i].thinGlass = t; }
        } else if (ar.load) ar.pos -= sizeof(tag);
    }
    {
        // lens: bloom size / colour, flare ghosts / streaks, bokeh shape, colour correction (a size-prefixed
        // block: fields added later leave older files' values in place)
        uint32_t tag = ar.load ? 0u : 0x534E454Cu;
        ar.pod(tag);
        if (!ar.load || tag == 0x534E454Cu) {
            uint32_t n = (uint32_t)sizeof(LensFX); ar.pod(n);
            if (!ar.load) ar.raw(&g_lens, sizeof(LensFX));
            else {
                std::vector<uint8_t> tmp(n);
                if (n) ar.raw(tmp.data(), n);
                LensFX l;
                std::memcpy(&l, tmp.data(), std::min<size_t>(n, sizeof(LensFX)));
                g_lens = l;
            }
        } else if (ar.load) { ar.pos -= sizeof(tag); g_lens = LensFX(); }
    }
    {
        uint32_t tag = ar.load ? 0u : 0x52434550u;   // specular workflow: intensity, fresnel (1.1)
        ar.pod(tag);
        if (!ar.load || tag == 0x52434550u) {
            uint32_t n = (uint32_t)app.scene.materials.size(); ar.pod(n);
            for (uint32_t i = 0; i < n; i++) {
                Material dflt; Material& mt = i < app.scene.materials.size() ? app.scene.materials[i] : dflt;
                float v[8] = { mt.specIntensity, mt.specColor[0], mt.specColor[1], mt.specColor[2], mt.specFresnel, mt.specFresnelColor[0], mt.specFresnelColor[1], mt.specFresnelColor[2] };
                ar.pod(v);
                if (ar.load && i < app.scene.materials.size()) {
                    mt.specIntensity = v[0]; for (int c = 0; c < 3; c++) { mt.specColor[c] = v[1 + c]; mt.specFresnelColor[c] = v[5 + c]; }
                    mt.specFresnel = v[4];
                }
            }
        } else if (ar.load) ar.pos -= sizeof(tag);
    }
    {
        uint32_t tag = ar.load ? 0u : 0x4B53414Du;   // scatter mask / fuzz with gloss (1.1)
        ar.pod(tag);
        if (!ar.load || tag == 0x4B53414Du) {
            uint32_t n = (uint32_t)app.scene.materials.size(); ar.pod(n);
            for (uint32_t i = 0; i < n; i++) {
                Material dflt; Material& mt = i < app.scene.materials.size() ? app.scene.materials[i] : dflt;
                float mk = mt.sssMask; uint8_t f = (uint8_t)((mt.fuzzMaskGloss ? 1 : 0) | (mt.sssMaskAlbedoAlpha ? 2 : 0) | (mt.sssMaskInvert ? 4 : 0));
                ar.pod(mk); ar.pod(f);
                if (ar.load && i < app.scene.materials.size()) { mt.sssMask = mk; mt.fuzzMaskGloss = f & 1; mt.sssMaskAlbedoAlpha = (f & 2) != 0; mt.sssMaskInvert = (f & 4) != 0; }
            }
        } else if (ar.load) ar.pos -= sizeof(tag);
    }
    {
        uint32_t tag = ar.load ? 0u : 0x4E4C454Du;   // hair melanin (1.1)
        ar.pod(tag);
        if (!ar.load || tag == 0x4E4C454Du) {
            uint32_t n = (uint32_t)app.scene.materials.size(); ar.pod(n);
            for (uint32_t i = 0; i < n; i++) {
                float a = i < app.scene.materials.size() ? app.scene.materials[i].melanin : -1.0f;
                float r = i < app.scene.materials.size() ? app.scene.materials[i].melaninRedness : 0.15f;
                ar.pod(a); ar.pod(r);
                if (ar.load && i < app.scene.materials.size()) { app.scene.materials[i].melanin = a; app.scene.materials[i].melaninRedness = r; }
            }
        } else if (ar.load) ar.pos -= sizeof(tag);
    }
    {
        uint32_t tag = ar.load ? 0u : 0x4D524F4Eu;   // shading normals per mesh (1.1)
        ar.pod(tag);
        if (!ar.load || tag == 0x4D524F4Eu) {
            uint32_t n = (uint32_t)app.scene.meshes.size(); ar.pod(n);
            for (uint32_t i = 0; i < n; i++) { float a = i < app.scene.meshes.size() ? app.scene.meshes[i].normalAngle : -1.0f; ar.pod(a); if (ar.load && i < app.scene.meshes.size()) app.scene.meshes[i].normalAngle = a; }
        } else if (ar.load) ar.pos -= sizeof(tag);
    }
    {
        uint32_t tag = ar.load ? 0u : 0x454D414Eu;   // character names (1.1)
        ar.pod(tag);
        if (!ar.load || tag == 0x454D414Eu) {
            ar.str(app.scene.displayName);
            uint32_t n = (uint32_t)app.scene.extras.size(); ar.pod(n);
            for (uint32_t i = 0; i < n; i++) {
                std::string nm = i < app.scene.extras.size() ? app.scene.extras[i].name : std::string();
                ar.str(nm);
                if (ar.load && i < app.scene.extras.size() && !nm.empty()) app.scene.extras[i].name = nm;
            }
            for (int i = 0; i < 3; i++) ar.str(app.studioLightNames[i]);
        } else if (ar.load) ar.pos -= sizeof(tag);
    }
    {
        uint32_t tag = ar.load ? 0u : 0x544F5650u;   // pivots of added characters and groups (1.1)
        ar.pod(tag);
        if (!ar.load || tag == 0x544F5650u) {
            uint32_t n = (uint32_t)app.scene.extras.size(); ar.pod(n);
            for (uint32_t i = 0; i < n; i++) {
                bool set = i < app.scene.extras.size() ? app.scene.extras[i].pivotSet : false;
                Vec3 pv = i < app.scene.extras.size() ? app.scene.extras[i].pivot : Vec3(0, 0, 0);
                ar.pod(set); ar.pod(pv);
                if (ar.load && i < app.scene.extras.size()) { app.scene.extras[i].pivotSet = set; app.scene.extras[i].pivot = pv; }
            }
            uint32_t g = (uint32_t)app.groups.size(); ar.pod(g);
            for (uint32_t i = 0; i < g; i++) {
                Vec3 off = i < app.groups.size() ? app.groups[i].pivotOffset : Vec3(0, 0, 0);
                ar.pod(off);
                if (ar.load && i < app.groups.size()) app.groups[i].pivotOffset = off;
            }
        } else if (ar.load) ar.pos -= sizeof(tag);
    }
    {
        uint32_t tag = ar.load ? 0u : 0x4E594B53u;   // sky name (1.1)
        ar.pod(tag);
        if (!ar.load || tag == 0x4E594B53u) ar.str(app.skyName);
        else if (ar.load) { ar.pos -= sizeof(tag); app.skyName.clear(); }
    }
    {
        uint32_t tag = ar.load ? 0u : 0x48545044u;   // glass depth (1.1)
        ar.pod(tag);
        if (!ar.load || tag == 0x48545044u) {
            uint32_t n = (uint32_t)app.scene.materials.size(); ar.pod(n);
            for (uint32_t i = 0; i < n; i++) { float d = i < app.scene.materials.size() ? app.scene.materials[i].glassDepth : 0.01f; ar.pod(d); if (ar.load && i < app.scene.materials.size()) app.scene.materials[i].glassDepth = d; }
        } else if (ar.load) ar.pos -= sizeof(tag);
    }
    {
        uint32_t tag = ar.load ? 0u : 0x314C434Du;
        ar.pod(tag);
        if (!ar.load || tag == 0x314C434Du) {
            uint32_t n = (uint32_t)app.physics.meshColliders.size(); ar.pod(n);
            if (ar.load) app.physics.meshColliders.assign(std::max<size_t>(n, app.scene.meshes.size()), 0);
            for (uint32_t i = 0; i < n; i++) ar.pod(app.physics.meshColliders[i]);
        } else if (ar.load) { ar.pos -= sizeof(tag); }
    }
    {
        uint32_t tag = ar.load ? 0u : 0x3247414Du;
        ar.pod(tag);
        if (!ar.load || tag == 0x3247414Du) {
            uint32_t n = (uint32_t)app.scene.materials.size(); ar.pod(n);
            for (uint32_t i = 0; i < n; i++) { uint8_t f = i < app.scene.materials.size() ? app.scene.materials[i].normalFlip : 0; ar.pod(f); if (ar.load && i < app.scene.materials.size()) app.scene.materials[i].normalFlip = f; }
            n = (uint32_t)app.scene.meshes.size(); ar.pod(n);
            for (uint32_t i = 0; i < n; i++) { bool t = i < app.scene.meshes.size() && app.scene.meshes[i].twoSided; ar.pod(t); if (ar.load && i < app.scene.meshes.size()) app.scene.meshes[i].twoSided = t; }
        }
    }
    {
        uint32_t tag = ar.load ? 0u : 0x314B4853u;
        ar.pod(tag);
        if (!ar.load || tag == 0x314B4853u) {
            ar.pod(app.shakeAmount); ar.pod(app.shakeSpeed); ar.pod(app.shakeRough); ar.pod(app.shakeRoll); ar.pod(app.shakeMove); ar.pod(app.shakeHitFrames);
        } else if (ar.load) ar.pos -= sizeof(tag);
    }
    {
        uint32_t tag = ar.load ? 0u : 0x314C4F52u;
        ar.pod(tag);
        if (!ar.load || tag == 0x314C4F52u) {
            uint32_t n = (uint32_t)app.scene.meshes.size(); ar.pod(n);
            for (uint32_t i = 0; i < n; i++) {
                int r = i < app.scene.meshes.size() ? app.scene.meshes[i].role : 0;
                ar.pod(r);
                if (ar.load && i < app.scene.meshes.size() && app.scene.meshes[i].role != r) { app.scene.meshes[i].role = r; roleFlags(app.scene.meshes[i]); }
            }
        } else if (ar.load) ar.pos -= sizeof(tag);
    }
    {
        uint32_t tag = ar.load ? 0u : 0x31545543u;
        ar.pod(tag);
        if (!ar.load || tag == 0x31545543u) {
            ar.pod(app.useCuts);
            ar.vec(app.cuts, [&](App::Cut& c) { ar.pod(c.frame); ar.pod(c.cam); });
        } else if (ar.load) ar.pos -= sizeof(tag);
    }
    // Material modules (1.1): tiling, map switches, detail normals, parallax
    {
        uint32_t tag = ar.load ? 0u : 0x3254414Du;
        ar.pod(tag);
        if (!ar.load || tag == 0x3254414Du) {
            uint32_t n = (uint32_t)app.scene.materials.size(); ar.pod(n);
            for (uint32_t i = 0; i < n; i++) {
                Material tmp; Material& m = i < app.scene.materials.size() ? app.scene.materials[i] : tmp;
                ar.pod(m.uvScale); ar.pod(m.uvOffset); ar.pod(m.uvRotation); ar.pod(m.texOff); ar.pod(m.texInvert); ar.pod(m.glossMap);
                ar.pod(m.normalConvention); ar.pod(m.texChannel);
                ar.pod(m.detailOn); ar.pod(m.texDetail); ar.pod(m.texDetailMask); ar.pod(m.detailMaskChannel); ar.pod(m.detailScale);
                ar.pod(m.detailStrength); ar.pod(m.detailFlipY);
                ar.pod(m.displacement); ar.pod(m.texHeight); ar.pod(m.heightChannel); ar.pod(m.pomDepth); ar.pod(m.pomDepthCenter);
                ar.pod(m.pomContrast); ar.pod(m.pomContrastCenter); ar.pod(m.pomOffset); ar.pod(m.pomQuality);
            }
        } else if (ar.load) ar.pos -= sizeof(tag);
    }
    // Material module modes (1.1)
    {
        uint32_t tag = ar.load ? 0u : 0x3354414Du;
        ar.pod(tag);
        if (!ar.load || tag == 0x3354414Du) {
            uint32_t n = (uint32_t)app.scene.materials.size(); ar.pod(n);
            for (uint32_t i = 0; i < n; i++) {
                Material tmp; Material& m = i < app.scene.materials.size() ? app.scene.materials[i] : tmp;
                ar.pod(m.modesSet); ar.pod(m.diffusionMode); ar.pod(m.transMode); ar.pod(m.reflectivityMode); ar.pod(m.reflectiveIndex);
                ar.pod(m.coatMode); ar.pod(m.emissionMode); ar.pod(m.heatKelvin); ar.pod(m.transparencyMode);
            }
        } else if (ar.load) ar.pos -= sizeof(tag);
    }
    // Triplanar, anisotropic / glint, height and vector displacement (1.1)
    {
        uint32_t tag = ar.load ? 0u : 0x3454414Du;
        ar.pod(tag);
        if (!ar.load || tag == 0x3454414Du) {
            uint32_t n = (uint32_t)app.scene.materials.size(); ar.pod(n);
            for (uint32_t i = 0; i < n; i++) {
                Material tmp; Material& m = i < app.scene.materials.size() ? app.scene.materials[i] : tmp;
                ar.pod(m.texMode); ar.pod(m.triplanarSpace); ar.pod(m.triplanarScale); ar.pod(m.triplanarSharpness);
                ar.pod(m.reflectionLobe); ar.pod(m.anisotropy); ar.pod(m.texAnisoDir); ar.pod(m.anisoSwapXY);
                ar.pod(m.glintIntensity); ar.pod(m.glintDensity); ar.pod(m.glintScale); ar.pod(m.glintRoughness);
                ar.pod(m.dispScale); ar.pod(m.dispMid); ar.pod(m.dispSubdiv); ar.pod(m.dispSmooth); ar.pod(m.dispRecalcNormals);
                ar.pod(m.texVector); ar.pod(m.vectorSpace);
                ar.pod(m.screenRepeats); ar.pod(m.screenFollow);
            }
        } else if (ar.load) ar.pos -= sizeof(tag);
    }
    rbVisit(app, ar);
}

void saveState(App& app, App::UndoEntry& e) {
    e.blob.clear(); e.refs.clear();
    Archive ar; ar.buf = &e.blob; ar.refs = &e.refs;
    visitState(app, ar);
}

void restoreState(App& app, App::UndoEntry& e) {
    Archive ar; ar.load = true; ar.buf = &e.blob; ar.refs = &e.refs;
    PhysicsSettings before = app.physics.settings;
    visitState(app, ar);
    auto validSel = [&]() {
        switch (app.selKind) {
        case App::SelMesh: return app.selIndex >= 0 && app.selIndex < (int)app.scene.meshes.size();
        case App::SelSnapshot: return app.selIndex >= 0 && app.selIndex < (int)app.snapshots.size();
        case App::SelCollider: return app.selIndex >= 0 && app.selIndex < (int)app.colliders.size();
        case App::SelLight: return app.selIndex >= 0 && app.selIndex < app.settings.lightCount;
        case App::SelCamera: return app.selIndex >= 0 && app.selIndex < (int)app.userCameras.size();
        case App::SelGroup: return app.selIndex >= 0 && app.selIndex < (int)app.groups.size();
        case App::SelExtra: return app.selIndex >= 0 && app.selIndex < (int)app.scene.extras.size() && !app.scene.extras[app.selIndex].removed;
        default: return true;
        }
    };
    if (!validSel()) { app.selKind = App::SelNone; app.selIndex = -1; }
    if (std::memcmp(&before, &app.physics.settings, sizeof(before)) != 0) app.physics.markDirty();
    app.timeJumped = true;
}

// Call once per frame after the UI.
void undoTrack(App& app) {
    if (ImGui::IsAnyItemActive() || ImGui::IsMouseDown(0) || ImGui::IsMouseDown(1) || ImGui::IsMouseDown(2)) return;
    App::UndoEntry e;
    saveState(app, e);
    if (!app.undoValid) { app.undoCurrent = std::move(e); app.undoValid = true; return; }
    if (e.blob == app.undoCurrent.blob) return;
    app.undoStack.push_back(std::move(app.undoCurrent));
    app.undoCurrent = std::move(e);
    app.redoStack.clear();
    const size_t kMaxSteps = 200;
    if (app.undoStack.size() > kMaxSteps) app.undoStack.erase(app.undoStack.begin());
}

void showToast(App& app, const std::string& text) { app.toast = text; app.toastUntil = ImGui::GetTime() + 1.5; }

static void swapGeo(Mesh& m, App::MeshGeo& g) {
    std::swap(m.vertices, g.vertices); std::swap(m.indices, g.indices); std::swap(m.parts, g.parts);
    std::swap(m.faceSizes, g.faceSizes); std::swap(m.faceVerts, g.faceVerts); std::swap(m.faceFirstTri, g.faceFirstTri);
    std::swap(m.wireIndices, g.wireIndices); std::swap(m.baseWireIndices, g.baseWireIndices); std::swap(m.controlPoint, g.controlPoint);
    std::swap(m.colorSetNames, g.colorSetNames); std::swap(m.colors, g.colors);
    std::swap(m.localMin, g.localMin); std::swap(m.localMax, g.localMax); std::swap(m.pivot, g.pivot);
    std::swap(m.subdivApplied, g.subdivApplied);
    std::swap(m.baseVertices, g.baseVertices); std::swap(m.baseIndices, g.baseIndices); std::swap(m.baseParts, g.baseParts);
    std::swap(m.baseColors, g.baseColors); std::swap(m.baseControlPoint, g.baseControlPoint);
}

// Before changing a mesh's geometry (an edit, a paint stroke): one undo step that brings it back.
void pushGeoUndo(App& app, int mi, const char* label) {
    if (mi < 0 || mi >= (int)app.scene.meshes.size()) return;
    app.geoDirty = true;
    App::UndoEntry e;
    e.geoMesh = mi;
    e.geo = std::make_shared<App::MeshGeo>();
    const Mesh& m = app.scene.meshes[mi];
    App::MeshGeo& g = *e.geo;
    g.vertices = m.vertices; g.indices = m.indices; g.parts = m.parts; g.faceSizes = m.faceSizes; g.faceVerts = m.faceVerts; g.faceFirstTri = m.faceFirstTri;
    g.wireIndices = m.wireIndices; g.baseWireIndices = m.baseWireIndices; g.controlPoint = m.controlPoint; g.colorSetNames = m.colorSetNames; g.colors = m.colors;
    g.localMin = m.localMin; g.localMax = m.localMax; g.pivot = m.pivot; g.subdivApplied = m.subdivApplied;
    g.baseVertices = m.baseVertices; g.baseIndices = m.baseIndices; g.baseParts = m.baseParts; g.baseColors = m.baseColors; g.baseControlPoint = m.baseControlPoint;
    e.label = label;
    app.undoStack.push_back(std::move(e));
    app.redoStack.clear();
    // geometry steps are big: keep the last 40 of them
    int geoCount = 0;
    for (int i = (int)app.undoStack.size() - 1; i >= 0; i--)
        if (app.undoStack[i].geoMesh >= 0 && ++geoCount > 40) { app.undoStack[i].geo.reset(); app.undoStack[i].geoMesh = -2; }
}

static bool stepGeo(App& app, App::UndoEntry& e) {
    if (e.geoMesh == -2) return true;
    if (e.geoMesh == -3) {
        if (e.texPixels && e.texIndex >= 0 && e.texIndex < (int)app.scene.textures.size() && e.texPixels->size() == app.scene.textures[e.texIndex].rgba.size()) {
            std::swap(app.scene.textures[e.texIndex].rgba, *e.texPixels);
            app.renderer.refreshTexture(app.scene, e.texIndex);
            app.renderer.invalidateRayTracing();
            const TextureData& T = app.scene.textures[e.texIndex];
            if (!T.path.empty()) stbi_write_png(T.path.c_str(), T.width, T.height, 4, T.rgba.data(), T.width * 4);
        }
        return true;
    }
    if (e.geoMesh < 0 || !e.geo) return false;
    if (e.geoMesh < (int)app.scene.meshes.size()) { swapGeo(app.scene.meshes[e.geoMesh], *e.geo); geometryRestored(app, e.geoMesh); }
    return true;
}

void undo(App& app) {
    appLog(LogAction, "Undo");
    if (app.undoStack.empty()) { showToast(app, "Nothing to undo"); return; }
    App::UndoEntry& top = app.undoStack.back();
    if (top.geoMesh != -1) {
        stepGeo(app, top);
        std::string l = top.label;
        app.redoStack.push_back(std::move(top));
        app.undoStack.pop_back();
        showToast(app, "Undo " + l + "  (" + std::to_string(app.undoStack.size()) + " left)");
        return;
    }
    app.redoStack.push_back(std::move(app.undoCurrent));
    app.undoCurrent = std::move(app.undoStack.back());
    app.undoStack.pop_back();
    restoreState(app, app.undoCurrent);
    showToast(app, "Undo  (" + std::to_string(app.undoStack.size()) + " left)");
}

void redo(App& app) {
    appLog(LogAction, "Redo");
    if (app.redoStack.empty()) { showToast(app, "Nothing to redo"); return; }
    App::UndoEntry& top = app.redoStack.back();
    if (top.geoMesh != -1) {
        stepGeo(app, top);
        std::string l = top.label;
        app.undoStack.push_back(std::move(top));
        app.redoStack.pop_back();
        showToast(app, "Redo " + l);
        return;
    }
    app.undoStack.push_back(std::move(app.undoCurrent));
    app.undoCurrent = std::move(app.redoStack.back());
    app.redoStack.pop_back();
    restoreState(app, app.undoCurrent);
    showToast(app, "Redo");
}
