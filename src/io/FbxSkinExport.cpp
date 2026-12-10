// Export the character (meshes + skeleton + skin weights) as ASCII FBX 7.4, at the bind pose, in cm, Y up.
// Maya, Unreal, Blender, 3ds Max and MotionBuilder read it as a skinned character: the joints with their
// rest orientations, each mesh's polygons (quads stay quads), normals, UVs and materials, a Skin deformer
// with a cluster per joint (its weights and bind matrices) and a bind pose. Meshes that aren't skinned go
// as plain meshes where they stand.
#include "StagerApp.h"

static void eulerXYZs(const Mat4& m, Vec3& outDeg) {
    Vec3 c0 = normalize(Vec3(m.m[0][0], m.m[1][0], m.m[2][0]));
    Vec3 c1 = normalize(Vec3(m.m[0][1], m.m[1][1], m.m[2][1]));
    Vec3 c2 = normalize(Vec3(m.m[0][2], m.m[1][2], m.m[2][2]));
    float r20 = c0.z, r21 = c1.z, r22 = c2.z, r10 = c0.y, r00 = c0.x, r01 = c1.x, r11 = c1.y;
    float x, y, z;
    if (std::fabs(r20) < 0.99999f) { y = std::asin(-std::clamp(r20, -1.0f, 1.0f)); x = std::atan2(r21, r22); z = std::atan2(r10, r00); }
    else { y = r20 < 0 ? kPi * 0.5f : -kPi * 0.5f; z = 0; x = std::atan2(r20 < 0 ? r01 : -r01, r11); }
    outDeg = Vec3(x, y, z) * (180.0f / kPi);
}

static std::string fbxName(std::string s) { for (char& c : s) if (c == '"' || c == ':') c = '_'; if (s.empty()) s = "unnamed"; return s; }

// a matrix in cm (translation x100), FBX order (column after column)
static void putMatrix(std::string& out, const Mat4& m) {
    char b[64];
    for (int col = 0; col < 4; col++)
        for (int r = 0; r < 4; r++) {
            double v = m.m[r][col];
            if (col == 3 && r < 3) v *= 100.0;
            snprintf(b, sizeof(b), (col || r) ? ",%.9g" : "%.9g", v);
            out += b;
        }
}

static bool exportCharacterFbx(App& app, const std::string& path, std::string& error, int& meshCount, int& jointCount) {
    Scene& sc = app.scene;
    // the joints in use
    std::vector<Joint> js;
    std::vector<int> jOfNode(sc.nodeCount(), -1);
    {
        std::vector<int> remap(sc.joints.size(), -1);
        for (size_t j = 0; j < sc.joints.size(); j++) if (sc.joints[j].owner >= 0 && sc.joints[j].node >= 0) { remap[j] = (int)js.size(); js.push_back(sc.joints[j]); }
        for (Joint& j : js) j.parent = j.parent >= 0 ? remap[j.parent] : -1;
        for (size_t j = 0; j < js.size(); j++) if (js[j].node < (int)jOfNode.size()) jOfNode[js[j].node] = (int)j;
    }
    const size_t J = js.size();
    std::vector<Mat4> RW(J);
    for (size_t j = 0; j < J; j++) RW[j] = sc.restWorld(js[j].node);
    // the meshes: the character's and props (not the set, the studio pieces or reference cubes)
    std::vector<int> meshes;
    for (int i = 0; i < (int)sc.meshes.size(); i++) {
        const Mesh& m = sc.meshes[i];
        if (m.deleted || !m.visible || m.stage != 0 || m.role == 2 || (m.prop && m.locked)) continue;
        if (m.vertices.empty()) continue;
        meshes.push_back(i);
    }
    if (meshes.empty() && J == 0) { error = "There's nothing to export (no visible meshes or joints)."; return false; }

    long long nextId = 2000000;
    auto id = [&]() { return nextId++; };
    std::string objs, conn;
    char line[1024];
    // joints
    std::vector<long long> jModel(J), jAttr(J);
    for (size_t j = 0; j < J; j++) {
        jModel[j] = id(); jAttr[j] = id();
        const Mat4 parent = js[j].parent >= 0 ? RW[js[j].parent] : Mat4::identity();
        const Mat4 local = inverse(parent) * RW[j];
        Vec3 r; eulerXYZs(local, r);
        const Vec3 t = local.translation() * 100.0f;
        const Vec3 s(length(Vec3(local.m[0][0], local.m[1][0], local.m[2][0])), length(Vec3(local.m[0][1], local.m[1][1], local.m[2][1])), length(Vec3(local.m[0][2], local.m[1][2], local.m[2][2])));
        const std::string nm = fbxName(js[j].name);
        snprintf(line, sizeof(line), "\tNodeAttribute: %lld, \"NodeAttribute::%s\", \"LimbNode\" {\n\t\tProperties70:  {\n\t\t\tP: \"Size\", \"double\", \"Number\", \"\",3\n\t\t}\n\t\tTypeFlags: \"Skeleton\"\n\t}\n", jAttr[j], nm.c_str());
        objs += line;
        snprintf(line, sizeof(line), "\tModel: %lld, \"Model::%s\", \"LimbNode\" {\n\t\tVersion: 232\n\t\tProperties70:  {\n"
                                     "\t\t\tP: \"Lcl Translation\", \"Lcl Translation\", \"\", \"A\",%.6f,%.6f,%.6f\n"
                                     "\t\t\tP: \"Lcl Rotation\", \"Lcl Rotation\", \"\", \"A\",%.6f,%.6f,%.6f\n"
                                     "\t\t\tP: \"Lcl Scaling\", \"Lcl Scaling\", \"\", \"A\",%.6f,%.6f,%.6f\n"
                                     "\t\t}\n\t\tShading: Y\n\t\tCulling: \"CullingOff\"\n\t}\n",
                 jModel[j], nm.c_str(), t.x, t.y, t.z, r.x, r.y, r.z, s.x, s.y, s.z);
        objs += line;
        snprintf(line, sizeof(line), "\tC: \"OO\",%lld,%lld\n\tC: \"OO\",%lld,%lld\n", jModel[j], js[j].parent >= 0 ? jModel[js[j].parent] : 0LL, jAttr[j], jModel[j]);
        conn += line;
    }
    // materials (each scene material once)
    std::map<int, long long> matId;
    auto material = [&](int mi) {
        auto it = matId.find(mi);
        if (it != matId.end()) return it->second;
        const long long mid = id();
        matId[mi] = mid;
        std::string nm = mi >= 0 && mi < (int)sc.materials.size() ? sc.materials[mi].name : std::string("Default");
        float col[3] = { 0.8f, 0.8f, 0.8f };
        if (mi >= 0 && mi < (int)sc.materials.size()) for (int k = 0; k < 3; k++) col[k] = std::pow(std::clamp(sc.materials[mi].baseColor[k], 0.0f, 1.0f), 2.2f);
        snprintf(line, sizeof(line), "\tMaterial: %lld, \"Material::%s\", \"\" {\n\t\tVersion: 102\n\t\tShadingModel: \"lambert\"\n\t\tMultiLayer: 0\n\t\tProperties70:  {\n"
                                     "\t\t\tP: \"DiffuseColor\", \"Color\", \"\", \"A\",%.4f,%.4f,%.4f\n\t\t\tP: \"Diffuse\", \"Vector3D\", \"Vector\", \"\",%.4f,%.4f,%.4f\n\t\t}\n\t}\n",
                 mid, fbxName(nm).c_str(), col[0], col[1], col[2], col[0], col[1], col[2]);
        objs += line;
        return mid;
    };
    std::string pose;
    int poseNodes = 0;
    for (size_t j = 0; j < J; j++) {
        pose += "\t\tPoseNode:  {\n\t\t\tNode: " + std::to_string(jModel[j]) + "\n\t\t\tMatrix: *16 {\n\t\t\t\ta: ";
        putMatrix(pose, RW[j]);
        pose += "\n\t\t\t}\n\t\t}\n";
        poseNodes++;
    }
    meshCount = 0;
    for (int mi : meshes) {
        const Mesh& m = sc.meshes[mi];
        const bool base = !m.baseVertices.empty() && m.subdivApplied > 0 && !m.skinned;
        const std::vector<Vertex>& V = base ? m.baseVertices : m.vertices;
        const std::vector<uint32_t>& I = base ? m.baseIndices : m.indices;
        const std::vector<MeshPart>& parts = base ? m.baseParts : m.parts;
        const size_t nV = V.size();
        // where each vertex is at the bind pose (world, metres), and its normal
        std::vector<Vec3> P(nV), N(nV);
        if (m.skinned) {
            std::vector<Mat4> pal(m.boneNodes.size(), Mat4::identity());
            for (size_t b = 0; b < m.boneNodes.size(); b++) pal[b] = sc.restWorld(m.boneNodes[b]) * m.geometryToBone[b];
            for (size_t v = 0; v < nV; v++) {
                const Vertex& x = V[v];
                Vec3 p(0, 0, 0), n(0, 0, 0); float ws = 0;
                for (int k = 0; k < 4; k++) if (x.weights[k] > 0 && x.bones[k] < pal.size()) {
                    p += pal[x.bones[k]].transformPoint(Vec3(x.pos[0], x.pos[1], x.pos[2])) * x.weights[k];
                    const Mat4& M = pal[x.bones[k]];
                    n += Vec3(M.m[0][0] * x.nrm[0] + M.m[0][1] * x.nrm[1] + M.m[0][2] * x.nrm[2], M.m[1][0] * x.nrm[0] + M.m[1][1] * x.nrm[1] + M.m[1][2] * x.nrm[2],
                              M.m[2][0] * x.nrm[0] + M.m[2][1] * x.nrm[1] + M.m[2][2] * x.nrm[2]) * x.weights[k];
                    ws += x.weights[k];
                }
                if (ws <= 0) { p = Vec3(x.pos[0], x.pos[1], x.pos[2]); n = Vec3(x.nrm[0], x.nrm[1], x.nrm[2]); }
                P[v] = p; N[v] = length(n) > 1e-8f ? normalize(n) : Vec3(0, 1, 0);
            }
        } else {
            const Mat4 g = m.instanceNodes.empty() ? m.userXform : m.userXform * instanceWorld(app.nodeWorld, m, 0);
            for (size_t v = 0; v < nV; v++) {
                const Vertex& x = V[v];
                P[v] = g.transformPoint(Vec3(x.pos[0], x.pos[1], x.pos[2]));
                Vec3 n(g.m[0][0] * x.nrm[0] + g.m[0][1] * x.nrm[1] + g.m[0][2] * x.nrm[2], g.m[1][0] * x.nrm[0] + g.m[1][1] * x.nrm[1] + g.m[1][2] * x.nrm[2],
                       g.m[2][0] * x.nrm[0] + g.m[2][1] * x.nrm[1] + g.m[2][2] * x.nrm[2]);
                N[v] = length(n) > 1e-8f ? normalize(n) : Vec3(0, 1, 0);
            }
        }
        // control points: vertices welded across UV seams (so the mesh stays one piece in Maya)
        std::vector<int> cp(nV);
        std::vector<int> cpFirst;
        {
            std::map<std::array<int64_t, 3>, int> cell;
            for (size_t v = 0; v < nV; v++) {
                std::array<int64_t, 3> k = { (int64_t)std::llround(P[v].x * 1e5), (int64_t)std::llround(P[v].y * 1e5), (int64_t)std::llround(P[v].z * 1e5) };
                auto it = cell.find(k);
                if (it == cell.end()) { it = cell.emplace(k, (int)cpFirst.size()).first; cpFirst.push_back((int)v); }
                cp[v] = it->second;
            }
        }
        // polygons (quads stay quads when the mesh has them) and the part / material of each
        std::vector<std::vector<uint32_t>> polys;
        std::vector<int> polyPart;
        auto partOfIndex = [&](uint32_t idx) { for (size_t p = 0; p < parts.size(); p++) if (idx >= parts[p].indexStart && idx < parts[p].indexStart + parts[p].indexCount) return (int)p; return 0; };
        if (!base && !m.faceSizes.empty() && m.faceFirstTri.size() == m.faceSizes.size() && m.subdivApplied == 0) {
            size_t s0 = 0;
            for (size_t f = 0; f < m.faceSizes.size(); f++) {
                std::vector<uint32_t> poly(m.faceVerts.begin() + s0, m.faceVerts.begin() + s0 + m.faceSizes[f]);
                s0 += m.faceSizes[f];
                bool ok = true; for (uint32_t v : poly) if (v >= nV) ok = false;
                if (!ok || poly.size() < 3) continue;
                polys.push_back(poly); polyPart.push_back(partOfIndex(m.faceFirstTri[f] * 3));
            }
        }
        if (polys.empty())
            for (size_t t = 0; t + 2 < I.size(); t += 3) { polys.push_back({ I[t], I[t + 1], I[t + 2] }); polyPart.push_back(partOfIndex((uint32_t)t)); }
        // materials this mesh uses, in order
        std::vector<int> mats; std::map<int, int> matLocal;
        for (int pp : polyPart) {
            const int sm = pp >= 0 && pp < (int)parts.size() ? parts[pp].material : 0;
            if (!matLocal.count(sm)) { matLocal[sm] = (int)mats.size(); mats.push_back(sm); }
        }
        const long long gId = id(), mId = id();
        const std::string nm = fbxName(m.name);
        std::string g;
        snprintf(line, sizeof(line), "\tGeometry: %lld, \"Geometry::%s\", \"Mesh\" {\n\t\tVertices: *%zu {\n\t\t\ta: ", gId, nm.c_str(), cpFirst.size() * 3);
        g += line;
        for (size_t c = 0; c < cpFirst.size(); c++) { const Vec3& p = P[cpFirst[c]]; snprintf(line, sizeof(line), c ? ",%.5f,%.5f,%.5f" : "%.5f,%.5f,%.5f", p.x * 100, p.y * 100, p.z * 100); g += line; }
        size_t nPV = 0; for (const auto& p : polys) nPV += p.size();
        snprintf(line, sizeof(line), "\n\t\t}\n\t\tPolygonVertexIndex: *%zu {\n\t\t\ta: ", nPV); g += line;
        bool firstV = true;
        for (const auto& poly : polys)
            for (size_t k = 0; k < poly.size(); k++) {
                int c = cp[poly[k]]; if (k + 1 == poly.size()) c = -c - 1;
                snprintf(line, sizeof(line), firstV ? "%d" : ",%d", c); g += line; firstV = false;
            }
        g += "\n\t\t}\n\t\tGeometryVersion: 124\n";
        snprintf(line, sizeof(line), "\t\tLayerElementNormal: 0 {\n\t\t\tVersion: 101\n\t\t\tName: \"\"\n\t\t\tMappingInformationType: \"ByPolygonVertex\"\n\t\t\tReferenceInformationType: \"Direct\"\n\t\t\tNormals: *%zu {\n\t\t\t\ta: ", nPV * 3); g += line;
        firstV = true;
        for (const auto& poly : polys) for (uint32_t v : poly) { snprintf(line, sizeof(line), firstV ? "%.5f,%.5f,%.5f" : ",%.5f,%.5f,%.5f", N[v].x, N[v].y, N[v].z); g += line; firstV = false; }
        g += "\n\t\t\t}\n\t\t}\n";
        snprintf(line, sizeof(line), "\t\tLayerElementUV: 0 {\n\t\t\tVersion: 101\n\t\t\tName: \"map1\"\n\t\t\tMappingInformationType: \"ByPolygonVertex\"\n\t\t\tReferenceInformationType: \"IndexToDirect\"\n\t\t\tUV: *%zu {\n\t\t\t\ta: ", nV * 2); g += line;
        for (size_t v = 0; v < nV; v++) { snprintf(line, sizeof(line), v ? ",%.6f,%.6f" : "%.6f,%.6f", V[v].uv[0], 1.0f - V[v].uv[1]); g += line; }
        snprintf(line, sizeof(line), "\n\t\t\t}\n\t\t\tUVIndex: *%zu {\n\t\t\t\ta: ", nPV); g += line;
        firstV = true;
        for (const auto& poly : polys) for (uint32_t v : poly) { snprintf(line, sizeof(line), firstV ? "%u" : ",%u", v); g += line; firstV = false; }
        g += "\n\t\t\t}\n\t\t}\n";
        snprintf(line, sizeof(line), "\t\tLayerElementMaterial: 0 {\n\t\t\tVersion: 101\n\t\t\tName: \"\"\n\t\t\tMappingInformationType: \"ByPolygon\"\n\t\t\tReferenceInformationType: \"IndexToDirect\"\n\t\t\tMaterials: *%zu {\n\t\t\t\ta: ", polys.size()); g += line;
        for (size_t p = 0; p < polys.size(); p++) {
            const int sm = polyPart[p] >= 0 && polyPart[p] < (int)parts.size() ? parts[polyPart[p]].material : 0;
            snprintf(line, sizeof(line), p ? ",%d" : "%d", matLocal[sm]); g += line;
        }
        g += "\n\t\t\t}\n\t\t}\n\t\tLayer: 0 {\n\t\t\tVersion: 100\n"
             "\t\t\tLayerElement:  {\n\t\t\t\tType: \"LayerElementNormal\"\n\t\t\t\tTypedIndex: 0\n\t\t\t}\n"
             "\t\t\tLayerElement:  {\n\t\t\t\tType: \"LayerElementMaterial\"\n\t\t\t\tTypedIndex: 0\n\t\t\t}\n"
             "\t\t\tLayerElement:  {\n\t\t\t\tType: \"LayerElementUV\"\n\t\t\t\tTypedIndex: 0\n\t\t\t}\n\t\t}\n\t}\n";
        objs += g;
        snprintf(line, sizeof(line), "\tModel: %lld, \"Model::%s\", \"Mesh\" {\n\t\tVersion: 232\n\t\tProperties70:  {\n\t\t}\n\t\tShading: T\n\t\tCulling: \"CullingOff\"\n\t}\n", mId, nm.c_str());
        objs += line;
        snprintf(line, sizeof(line), "\tC: \"OO\",%lld,0\n\tC: \"OO\",%lld,%lld\n", mId, gId, mId); conn += line;
        for (int sm : mats) { snprintf(line, sizeof(line), "\tC: \"OO\",%lld,%lld\n", material(sm), mId); conn += line; }
        pose += "\t\tPoseNode:  {\n\t\t\tNode: " + std::to_string(mId) + "\n\t\t\tMatrix: *16 {\n\t\t\t\ta: ";
        putMatrix(pose, Mat4::identity());
        pose += "\n\t\t\t}\n\t\t}\n";
        poseNodes++;
        // skin: a cluster per joint that has weight on this mesh
        if (m.skinned && J > 0) {
            std::map<int, std::vector<std::pair<int, float>>> perJoint;   // joint -> (control point, weight)
            std::vector<char> done(cpFirst.size(), 0);
            for (size_t c = 0; c < cpFirst.size(); c++) {
                const Vertex& x = V[cpFirst[c]];
                for (int k = 0; k < 4; k++) {
                    if (x.weights[k] <= 0 || x.bones[k] >= m.boneNodes.size()) continue;
                    const int node = m.boneNodes[x.bones[k]];
                    const int j = node >= 0 && node < (int)jOfNode.size() ? jOfNode[node] : -1;
                    if (j >= 0) perJoint[j].push_back({ (int)c, x.weights[k] });
                }
            }
            const long long skinId = id();
            snprintf(line, sizeof(line), "\tDeformer: %lld, \"Deformer::%s_skin\", \"Skin\" {\n\t\tVersion: 101\n\t\tLink_DeformAcuracy: 50\n\t}\n", skinId, nm.c_str());
            objs += line;
            snprintf(line, sizeof(line), "\tC: \"OO\",%lld,%lld\n", skinId, gId); conn += line;
            for (auto& [j, ws] : perJoint) {
                const long long clId = id();
                std::string cl;
                snprintf(line, sizeof(line), "\tDeformer: %lld, \"SubDeformer::%s\", \"Cluster\" {\n\t\tVersion: 100\n\t\tUserData: \"\", \"\"\n\t\tIndexes: *%zu {\n\t\t\ta: ", clId, fbxName(js[j].name).c_str(), ws.size());
                cl += line;
                for (size_t k = 0; k < ws.size(); k++) { snprintf(line, sizeof(line), k ? ",%d" : "%d", ws[k].first); cl += line; }
                snprintf(line, sizeof(line), "\n\t\t}\n\t\tWeights: *%zu {\n\t\t\ta: ", ws.size()); cl += line;
                for (size_t k = 0; k < ws.size(); k++) { snprintf(line, sizeof(line), k ? ",%.6f" : "%.6f", ws[k].second); cl += line; }
                cl += "\n\t\t}\n\t\tTransform: *16 {\n\t\t\ta: ";
                putMatrix(cl, inverse(RW[j]));
                cl += "\n\t\t}\n\t\tTransformLink: *16 {\n\t\t\ta: ";
                putMatrix(cl, RW[j]);
                cl += "\n\t\t}\n\t}\n";
                objs += cl;
                snprintf(line, sizeof(line), "\tC: \"OO\",%lld,%lld\n\tC: \"OO\",%lld,%lld\n", clId, skinId, jModel[j], clId); conn += line;
            }
        }
        meshCount++;
    }
    jointCount = (int)J;
    const long long poseId = id();
    if (poseNodes > 0) {
        snprintf(line, sizeof(line), "\tPose: %lld, \"Pose::BindPose\", \"BindPose\" {\n\t\tType: \"BindPose\"\n\t\tVersion: 100\n\t\tNbPoseNodes: %d\n", poseId, poseNodes);
        objs += line; objs += pose; objs += "\t}\n";
    }

    FILE* f = _wfopen(toWide(path).c_str(), L"wb");
    if (!f) { error = "Couldn't write to that file (is it open in another program?)."; return false; }
    fprintf(f, "; FBX 7.4.0 project file\n; Exported from Stager %s (character: meshes, skeleton, skin)\n\n", kVersion);
    fprintf(f, "FBXHeaderExtension:  {\n\tFBXHeaderVersion: 1003\n\tFBXVersion: 7400\n\tCreator: \"Stager %s\"\n}\n", kVersion);
    fprintf(f, "GlobalSettings:  {\n\tVersion: 1000\n\tProperties70:  {\n"
               "\t\tP: \"UpAxis\", \"int\", \"Integer\", \"\",1\n\t\tP: \"UpAxisSign\", \"int\", \"Integer\", \"\",1\n"
               "\t\tP: \"FrontAxis\", \"int\", \"Integer\", \"\",2\n\t\tP: \"FrontAxisSign\", \"int\", \"Integer\", \"\",1\n"
               "\t\tP: \"CoordAxis\", \"int\", \"Integer\", \"\",0\n\t\tP: \"CoordAxisSign\", \"int\", \"Integer\", \"\",1\n"
               "\t\tP: \"UnitScaleFactor\", \"double\", \"Number\", \"\",1\n\t\tP: \"OriginalUnitScaleFactor\", \"double\", \"Number\", \"\",1\n\t}\n}\n");
    fprintf(f, "Definitions:  {\n\tVersion: 100\n\tCount: 6\n"
               "\tObjectType: \"GlobalSettings\" {\n\t\tCount: 1\n\t}\n\tObjectType: \"Model\" {\n\t\tCount: %zu\n\t}\n"
               "\tObjectType: \"NodeAttribute\" {\n\t\tCount: %zu\n\t}\n\tObjectType: \"Geometry\" {\n\t\tCount: %d\n\t}\n"
               "\tObjectType: \"Material\" {\n\t\tCount: %zu\n\t}\n\tObjectType: \"Deformer\" {\n\t\tCount: 1\n\t}\n\tObjectType: \"Pose\" {\n\t\tCount: 1\n\t}\n}\n",
            J + meshCount, J, meshCount, matId.size());
    fprintf(f, "Objects:  {\n%s}\nConnections:  {\n%s}\n", objs.c_str(), conn.c_str());
    const bool ok = ferror(f) == 0;
    fclose(f);
    if (!ok) error = "Writing the file failed (disk full?).";
    return ok;
}

void exportCharacterDialog(App& app) {
    std::string name = app.scene.displayName.empty() ? std::string("character") : stemName(app.scene.displayName);
    std::string p = saveFileDialog(app.hwnd, L"FBX character (*.fbx)\0*.fbx\0", L"fbx", name + "_rigged.fbx");
    if (p.empty()) return;
    std::string err;
    int nm = 0, nj = 0;
    if (exportCharacterFbx(app, p, err, nm, nj))
        app.message = "Exported " + std::to_string(nm) + " mesh(es) and " + std::to_string(nj) + " joints with their skin weights, at the bind pose (cm, Y up), to:\n" + p +
                      "\n\nMaya: File > Import. Unreal: import as a Skeletal Mesh. Blender: File > Import > FBX."
                      "\nAnimation: File > Export > Animation (FBX) onto the same skeleton.";
    else app.message = "Could not export the character:\n\n" + err;
}
