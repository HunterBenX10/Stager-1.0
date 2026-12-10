// Export the rig to Maya: a Python script (maya.cmds) that rebuilds Stager's rig on the same character -
// control curves in offset groups (zeroed, like a Maya rig), FK constraints on the joints, each IK limb as an
// FK chain + an IK chain (RP solver, pole vector) blending the bind joints through an ikFk attribute, the IK
// spine as hips / chest controls with the spine between following both, Stager's constraints, and its set
// driven keys. The rig's data travels in the script as JSON (cm, Y up, Maya's matrix order).
#include <functional>
#include "StagerApp.h"

static std::string mjStr(const std::string& s) {
    std::string o = "\"";
    for (char c : s) { if (c == '"' || c == '\\') { o += '\\'; o += c; } else if ((unsigned char)c < 0x20) o += ' '; else o += c; }
    return o + "\"";
}
static std::string mjNum(float v) { char b[32]; snprintf(b, sizeof(b), "%.6g", std::isfinite(v) ? v : 0.0f); return b; }
static std::string mjBare(const std::string& n) { size_t c = n.find_last_of(':'); return c == std::string::npos ? n : n.substr(c + 1); }
static std::string mjSafe(const std::string& n) {
    std::string o; for (char ch : n) o += (std::isalnum((unsigned char)ch) || ch == '_') ? ch : '_';
    if (o.empty() || std::isdigit((unsigned char)o[0])) o = "n_" + o;
    return o;
}
static std::string mjMatrix(const Mat4& m) {
    std::string s = "[";
    for (int col = 0; col < 4; col++) for (int r = 0; r < 4; r++) {
        float v = m.m[r][col]; if (col == 3 && r < 3) v *= 100.0f;
        if (col || r) s += ",";
        s += mjNum(v);
    }
    return s + "]";
}

static const char* kMayaBuilder = R"PY(# Stager rig -> Maya
# Rebuilds the rig made in Stager on the same character: control curves in zeroed offset groups, FK driving the
# joints, IK limbs (an FK and an IK chain blending the bind joints by each IK control's ikFk), the spine,
# Stager's constraints and set driven keys. Units: cm, Y up.
#   1. Bring the character in first: File > Import the FBX from Stager (File > Export > Character), or the
#      character's own FBX - the joint names must match.
#   2. Run this script (Script Editor > File > Source Script...), or paste it in a Python tab and run it.
import json
import maya.cmds as cmds

RIG = json.loads(r'''@RIG_JSON@''')

def _find(name):
    if not name:
        return None
    if cmds.objExists(name):
        hits = cmds.ls(name, long=True) or []
        return hits[0] if len(hits) == 1 else name
    hits = cmds.ls('*:' + name, long=True) or []
    return hits[0] if hits else None

def _shape(c):
    s = c['size']
    kind = c['shape']
    normal = [(1, 0, 0), (0, 1, 0), (0, 0, 1)][max(0, min(2, c['axis']))]
    sx, sy, sz = c.get('scale', [1, 1, 1])
    if kind in ('box', 'square'):
        h = s
        pts = [(-h, -h, -h), (h, -h, -h), (h, -h, h), (-h, -h, h), (-h, -h, -h), (-h, h, -h), (h, h, -h), (h, -h, -h), (h, h, -h),
               (h, h, h), (h, -h, h), (h, h, h), (-h, h, h), (-h, -h, h), (-h, h, h), (-h, h, -h)]
        crv = cmds.curve(d=1, p=[(p[0] * sx, p[1] * sy, p[2] * sz) for p in pts], n=c['name'])
    elif kind == 'sphere':
        crv = cmds.circle(nr=(1, 0, 0), r=s, ch=False, n=c['name'])[0]
        for nr in ((0, 1, 0), (0, 0, 1)):
            t = cmds.circle(nr=nr, r=s, ch=False)[0]
            cmds.parent(cmds.listRelatives(t, s=True, f=True), crv, r=True, s=True)
            cmds.delete(t)
    elif kind == 'diamond':
        h = s
        pts = [(0, h, 0), (h, 0, 0), (0, -h, 0), (-h, 0, 0), (0, h, 0), (0, 0, h), (0, -h, 0), (0, 0, -h), (0, h, 0),
               (h, 0, 0), (0, 0, h), (-h, 0, 0), (0, 0, -h), (h, 0, 0)]
        crv = cmds.curve(d=1, p=pts, n=c['name'])
    else:
        crv = cmds.circle(nr=normal, r=s, ch=False, n=c['name'])[0]
    for sh in cmds.listRelatives(crv, s=True, f=True) or []:
        cmds.setAttr(sh + '.overrideEnabled', 1)
        cmds.setAttr(sh + '.overrideRGBColors', 1)
        cmds.setAttr(sh + '.overrideColorRGB', *c['color'])
    return crv

def _weights(con, fn, values):
    names = fn(con, q=True, wal=True) or []
    for n, v in zip(names, values):
        cmds.setAttr(con + '.' + n, v)
    return names

def _chain(bind, suffix, holder):
    out = []
    for n in bind:
        cmds.select(cl=True)
        j = cmds.joint(n=n.split('|')[-1].split(':')[-1] + suffix)
        cmds.xform(j, ws=True, m=cmds.xform(n, q=True, ws=True, m=True))
        j = cmds.parent(j, out[-1] if out else holder)[0]
        cmds.makeIdentity(j, apply=True, r=True, s=True)
        out.append(j)
    return out

def build():
    missing = [j for j in RIG['joints'] if not _find(j)]
    if len(missing) > len(RIG['joints']) // 2:
        cmds.confirmDialog(t='Stager rig', m='Import the character first: %d of its %d joints are not in this scene.' % (len(missing), len(RIG['joints'])))
        return
    root = cmds.group(em=True, n=RIG['name'] + '_rig')
    ctrl, zero = {}, {}
    for c in RIG['controls']:
        crv = _shape(c)
        z = cmds.group(em=True, n=c['name'] + '_zero')
        crv = cmds.parent(crv, z)[0]
        cmds.xform(z, ws=True, m=c['zero'])
        cmds.xform(crv, os=True, t=(0, 0, 0), ro=(0, 0, 0), s=(1, 1, 1))
        p = c.get('parent')
        if p and p in ctrl:
            z = cmds.parent(z, ctrl[p])[0]
        else:
            z = cmds.parent(z, root)[0]
            pb = _find(c.get('parentBone'))
            if pb:
                cmds.parentConstraint(pb, z, mo=True)
        ctrl[c['name']] = crv
        zero[c['name']] = z
    # IK limbs
    handled = set()
    for ik in RIG['iks']:
        bind = [_find(ik['upper']), _find(ik['lower']), _find(ik['end'])]
        if None in bind or ik['ctrl'] not in ctrl:
            continue
        for b in (ik['upper'], ik['lower'], ik['end']):
            handled.add(b)
        ic = ctrl[ik['ctrl']]
        holder = cmds.group(em=True, n=ik['ctrl'] + '_chains', p=root)
        par = cmds.listRelatives(bind[0], p=True, f=True)
        if par:
            cmds.parentConstraint(par[0], holder, mo=False)
        fkj = _chain(bind, '_FK', holder)
        ikj = _chain(bind, '_IK', holder)
        cmds.setAttr(holder + '.v', 0)
        h = cmds.ikHandle(sj=ikj[0], ee=ikj[2], sol='ikRPsolver', n=ik['ctrl'] + '_ikHandle')[0]
        h = cmds.parent(h, ic)[0]
        cmds.setAttr(h + '.v', 0)
        if ik.get('pole') in ctrl:
            cmds.poleVectorConstraint(ctrl[ik['pole']], h)
        cmds.orientConstraint(ic, ikj[2], mo=True)
        for fc, fj in zip(ik['fk'], fkj):
            if fc in ctrl:
                cmds.orientConstraint(ctrl[fc], fj, mo=True)
        if not cmds.attributeQuery('ikFk', n=ic, ex=True):
            cmds.addAttr(ic, ln='ikFk', at='double', min=0, max=1, dv=ik['ikfk'], k=True)
        rev = cmds.createNode('reverse', n=ik['ctrl'] + '_ikFk_rev')
        cmds.connectAttr(ic + '.ikFk', rev + '.inputX')
        for b, f, i in zip(bind, fkj, ikj):
            oc = cmds.orientConstraint(f, i, b, mo=False)[0]
            w = cmds.orientConstraint(oc, q=True, wal=True)
            cmds.connectAttr(rev + '.outputX', oc + '.' + w[0])
            cmds.connectAttr(ic + '.ikFk', oc + '.' + w[1])
        for fc in ik['fk']:
            if fc in zero:
                cmds.connectAttr(rev + '.outputX', zero[fc] + '.v', f=True)
        cmds.connectAttr(ic + '.ikFk', zero[ik['ctrl']] + '.v', f=True)
        if ik.get('pole') in zero:
            cmds.connectAttr(ic + '.ikFk', zero[ik['pole']] + '.v', f=True)
    # the spine between the hips and chest controls follows both
    for sp in RIG['spines']:
        if sp['hips'] not in ctrl or sp['chest'] not in ctrl:
            continue
        js = [_find(n) for n in sp['joints']]
        js = [j for j in js if j]
        for k, j in enumerate(js):
            f = (k + 1.0) / (len(js) + 1.0)
            oc = cmds.orientConstraint(ctrl[sp['hips']], ctrl[sp['chest']], j, mo=True)[0]
            _weights(oc, cmds.orientConstraint, [1.0 - f, f])
            handled.add(j.split('|')[-1].split(':')[-1])
    # FK and the rest: controls drive their joints
    for c in RIG['controls']:
        b = _find(c.get('bone'))
        if not b or c.get('bone') in handled or c['con'] in ('', 'ik'):
            continue
        if c['con'] == 'parent':
            cmds.parentConstraint(ctrl[c['name']], b, mo=True)
        elif c['con'] == 'orient':
            cmds.orientConstraint(ctrl[c['name']], b, mo=True)
        elif c['con'] == 'point':
            cmds.pointConstraint(ctrl[c['name']], b, mo=True)
    # Stager's constraints
    fns = {'parent': cmds.parentConstraint, 'point': cmds.pointConstraint, 'orient': cmds.orientConstraint, 'scale': cmds.scaleConstraint}
    axes = [(1, 0, 0), (0, 1, 0), (0, 0, 1), (-1, 0, 0), (0, -1, 0), (0, 0, -1)]
    for k in RIG['constraints']:
        d = ctrl.get(k['driven']) or _find(k['driven'])
        ts = [ctrl.get(t) or _find(t) for t in k['targets']]
        ws = [w for t, w in zip(ts, k['weights']) if t]
        ts = [t for t in ts if t]
        if not d or not ts:
            print('Stager rig: skipped a %s constraint on %s (not found)' % (k['type'], k['driven']))
            continue
        if k['type'] == 'aim':
            con = cmds.aimConstraint(ts + [d], aimVector=axes[k['aim']], upVector=axes[k['up']], worldUpType='vector', worldUpVector=(0, 1, 0), mo=False)[0]
            _weights(con, cmds.aimConstraint, ws)
        else:
            fn = fns[k['type']]
            con = fn(ts + [d], mo=bool(k['maintain']))[0]
            _weights(con, fn, ws)
    # set driven keys
    for s in RIG['sdks']:
        dn, da = s['driven'].rsplit('.', 1)
        rn, ra = s['driver'].rsplit('.', 1)
        dnode = ctrl.get(dn) or _find(dn)
        rnode = ctrl.get(rn) or _find(rn)
        if not dnode or not rnode:
            continue
        for node, a in ((dnode, da), (rnode, ra)):
            if not cmds.attributeQuery(a, n=node, ex=True):
                cmds.addAttr(node, ln=a, at='double', k=True)
        sd = 100.0 if ra in ('tx', 'ty', 'tz') else 1.0
        sv = 100.0 if da in ('tx', 'ty', 'tz') else 1.0
        for dv, v in zip(s['dv'], s['v']):
            cmds.setDrivenKeyframe(dnode + '.' + da, cd=rnode + '.' + ra, dv=dv * sd, v=v * sv, itt='linear', ott='linear')
    cmds.select(root)
    print('Stager rig built: %d controls, %d IK limbs, %d constraints, %d driven keys' % (len(ctrl), len(RIG['iks']), len(RIG['constraints']), len(RIG['sdks'])))

build()
)PY";

static const char* kBlenderBuilder = R"PY(# Stager rig -> Blender
# Rebuilds the rig made in Stager on the same character, as control bones in its armature: custom shapes,
# FK driving the deform bones (Child Of, keeping their place), IK limbs (an IK constraint with its pole and
# an ikFk property on the IK control blending FK and IK), the spine, Stager's constraints and its set driven
# keys (as drivers). Stager's space (cm, Y up) is fitted onto the armature from the joints' positions, so the
# FBX import's axis and unit settings don't matter.
#   1. Import the character first: File > Import > FBX (Stager's File > Export > Character, or its own FBX).
#   2. Scripting workspace > Open this file > Run Script.
import json, math
import bpy
from mathutils import Matrix, Vector

RIG = json.loads(r'''@RIG_JSON@''')

def _armature():
    best, score = None, -1
    for ob in bpy.context.scene.objects:
        if ob.type != 'ARMATURE':
            continue
        names = set(b.name.split(':')[-1] for b in ob.data.bones)
        s = sum(1 for j in RIG['joints'] if j in names)
        if s > score:
            best, score = ob, s
    return best

def _bone_name(arm, name):
    if not name:
        return None
    if name in arm.data.bones:
        return name
    for b in arm.data.bones:
        if b.name.split(':')[-1] == name:
            return b.name
    return None

def _fit(arm):
    # Stager joint positions -> the armature's bone heads (armature space): the best of the 24 axis-aligned
    # turns, a uniform scale and an offset
    pairs = []
    for j, p in RIG['jointPos'].items():
        bn = _bone_name(arm, j)
        if bn:
            pairs.append((Vector(p), arm.data.bones[bn].head_local.copy()))
    if len(pairs) < 3:
        raise RuntimeError('Too few of the joints are in this armature - import the character first.')
    cs = sum((a for a, b in pairs), Vector()) / len(pairs)
    cd = sum((b for a, b in pairs), Vector()) / len(pairs)
    rots = []
    for perm in ((0, 1, 2), (0, 2, 1), (1, 0, 2), (1, 2, 0), (2, 0, 1), (2, 1, 0)):
        for sx in (1, -1):
            for sy in (1, -1):
                for sz in (1, -1):
                    m = Matrix(((0, 0, 0), (0, 0, 0), (0, 0, 0)))
                    sg = (sx, sy, sz)
                    for r in range(3):
                        m[r][perm[r]] = sg[r]
                    if abs(m.determinant() - 1) < 1e-6:
                        rots.append(m)
    best = None
    for R in rots:
        num = sum(((R @ (a - cs)).dot(b - cd) for a, b in pairs))
        den = sum(((a - cs).length_squared for a, b in pairs)) or 1.0
        s = num / den
        if s <= 0:
            continue
        err = sum(((R @ (a - cs)) * s - (b - cd)).length_squared for a, b in pairs)
        if best is None or err < best[0]:
            best = (err, R, s)
    _, R, s = best
    return R, s, cs, cd

def _shape_mesh(kind, axis):
    name = 'StagerShape_%s_%d' % (kind, axis)
    if name in bpy.data.objects:
        return bpy.data.objects[name]
    verts, edges = [], []
    def ring(normal):
        base = len(verts)
        for k in range(24):
            a = 2 * math.pi * k / 24
            c, s = math.cos(a), math.sin(a)
            v = [0.0, 0.0, 0.0]
            u = [i for i in range(3) if i != normal]
            v[u[0]], v[u[1]] = c, s
            verts.append(v)
            edges.append((base + k, base + (k + 1) % 24))
    if kind in ('box', 'square'):
        c = [(-1, -1, -1), (1, -1, -1), (1, 1, -1), (-1, 1, -1), (-1, -1, 1), (1, -1, 1), (1, 1, 1), (-1, 1, 1)]
        verts = [list(p) for p in c]
        edges = [(0, 1), (1, 2), (2, 3), (3, 0), (4, 5), (5, 6), (6, 7), (7, 4), (0, 4), (1, 5), (2, 6), (3, 7)]
    elif kind == 'sphere':
        for n in range(3):
            ring(n)
    elif kind == 'diamond':
        verts = [[1, 0, 0], [-1, 0, 0], [0, 1, 0], [0, -1, 0], [0, 0, 1], [0, 0, -1]]
        edges = [(0, 2), (0, 3), (0, 4), (0, 5), (1, 2), (1, 3), (1, 4), (1, 5), (2, 4), (4, 3), (3, 5), (5, 2)]
    else:
        ring(axis)
    me = bpy.data.meshes.new(name)
    me.from_pydata(verts, edges, [])
    ob = bpy.data.objects.new(name, me)
    col = bpy.data.collections.get('StagerShapes') or bpy.data.collections.new('StagerShapes')
    if col.name not in bpy.context.scene.collection.children:
        bpy.context.scene.collection.children.link(col)
    col.objects.link(ob)
    col.hide_viewport = True
    col.hide_render = True
    return ob

def _child_of(pb, arm, sub, loc=True, rot=True, scale=False, influence=1.0):
    c = pb.constraints.new('CHILD_OF')
    c.target = arm
    c.subtarget = sub
    c.use_location_x = c.use_location_y = c.use_location_z = loc
    c.use_rotation_x = c.use_rotation_y = c.use_rotation_z = rot
    c.use_scale_x = c.use_scale_y = c.use_scale_z = scale
    c.inverse_matrix = arm.pose.bones[sub].matrix.inverted()
    c.influence = influence
    return c

def _driver(owner, path, arm, ctrl, prop, expr, index=-1):
    fc = owner.driver_add(path, index) if index >= 0 else owner.driver_add(path)
    d = fc.driver
    d.type = 'SCRIPTED'
    v = d.variables.new()
    v.name = 'ik'
    v.targets[0].id = arm
    v.targets[0].data_path = 'pose.bones["%s"]["%s"]' % (ctrl, prop)
    d.expression = expr
    return fc

def _signed(v1, v2, normal):
    a = v1.angle(v2)
    return -a if normal.dot(v1.cross(v2)) < 0 else a

def build():
    arm = _armature()
    if arm is None:
        raise RuntimeError('No armature with these joints - import the character first (File > Import > FBX).')
    R, s, cs, cd = _fit(arm)
    def place(m16):
        # Stager matrix (cm, Maya order) -> armature space
        M = Matrix([[m16[0], m16[4], m16[8], m16[12]], [m16[1], m16[5], m16[9], m16[13]], [m16[2], m16[6], m16[10], m16[14]], [0, 0, 0, 1]])
        rot = R @ M.to_3x3().normalized()
        pos = R @ (M.translation - cs) * s + cd
        out = rot.to_4x4()
        out.translation = pos
        return out
    bpy.context.view_layer.objects.active = arm
    bpy.ops.object.mode_set(mode='EDIT')
    eb = arm.data.edit_bones
    name = {}
    for c in RIG['controls']:
        b = eb.new('CTRL_' + c['name'])
        M = place(c['zero'])
        b.head = Vector((0, 0, 0))
        b.tail = Vector((0, max(c['size'] * s, 0.001), 0))
        b.matrix = M
        b.use_deform = False
        name[c['name']] = b.name
    for c in RIG['controls']:
        b = eb[name[c['name']]]
        if c.get('parent') in name:
            b.parent = eb[name[c['parent']]]
        else:
            pb = _bone_name(arm, c.get('parentBone'))
            if pb:
                b.parent = eb[pb]
    # IK pole angles from the edit-mode bones
    poles = {}
    for ik in RIG['iks']:
        up, lo = _bone_name(arm, ik['upper']), _bone_name(arm, ik['lower'])
        if up and lo and ik.get('pole') in name:
            base, end = eb[up], eb[lo]
            pole_loc = eb[name[ik['pole']]].head
            pn = (end.tail - base.head).cross(pole_loc - base.head)
            proj = pn.cross(base.tail - base.head)
            poles[ik['ctrl']] = _signed(base.x_axis, proj, base.tail - base.head)
    bpy.ops.object.mode_set(mode='POSE')
    pbs = arm.pose.bones
    for c in RIG['controls']:
        pb = pbs[name[c['name']]]
        pb.custom_shape = _shape_mesh(c['shape'], c['axis'])
        sc = c.get('scale', [1, 1, 1])
        pb.custom_shape_scale_xyz = (sc[0], sc[1], sc[2]) if c['shape'] in ('box', 'square') else (1, 1, 1)
        pb.use_custom_shape_bone_size = True
        pb.rotation_mode = 'XYZ'
        try:
            pb.color.palette = 'CUSTOM'
            pb.color.custom.normal = c['color']
            pb.color.custom.select = (1.0, 1.0, 1.0)
            pb.color.custom.active = (1.0, 1.0, 1.0)
        except Exception:
            pass
    bpy.context.view_layer.update()
    handled = set()
    # IK limbs: FK (Child Of the FK controls), then IK on top with influence ikFk
    for ik in RIG['iks']:
        up, lo, en = _bone_name(arm, ik['upper']), _bone_name(arm, ik['lower']), _bone_name(arm, ik['end'])
        if not (up and lo and en) or ik['ctrl'] not in name:
            continue
        handled.update((up, lo, en))
        ic = name[ik['ctrl']]
        pbs[ic]['ikFk'] = float(ik['ikfk'])
        for fc, bn in zip(ik['fk'], (up, lo, en)):
            if fc in name:
                _child_of(pbs[bn], arm, name[fc], loc=False, rot=True)
        k = pbs[lo].constraints.new('IK')
        k.target = arm
        k.subtarget = ic
        if ik.get('pole') in name:
            k.pole_target = arm
            k.pole_subtarget = name[ik['pole']]
            k.pole_angle = poles.get(ik['ctrl'], 0.0)
        k.chain_count = 2
        _driver(k, 'influence', arm, ic, 'ikFk', 'ik')
        hand = _child_of(pbs[en], arm, ic, loc=False, rot=True)
        _driver(hand, 'influence', arm, ic, 'ikFk', 'ik')
    # spine between the hips and chest controls
    for sp in RIG['spines']:
        if sp['hips'] not in name or sp['chest'] not in name:
            continue
        js = [b for b in (_bone_name(arm, n) for n in sp['joints']) if b]
        for k, bn in enumerate(js):
            f = (k + 1.0) / (len(js) + 1.0)
            _child_of(pbs[bn], arm, name[sp['hips']], loc=False, rot=True, influence=1.0)
            _child_of(pbs[bn], arm, name[sp['chest']], loc=False, rot=True, influence=f)
            handled.add(bn)
    # FK and the rest
    for c in RIG['controls']:
        bn = _bone_name(arm, c.get('bone'))
        if not bn or bn in handled or c['con'] in ('', 'ik'):
            continue
        if c['con'] == 'parent':
            _child_of(pbs[bn], arm, name[c['name']])
        elif c['con'] == 'orient':
            _child_of(pbs[bn], arm, name[c['name']], loc=False, rot=True)
        elif c['con'] == 'point':
            _child_of(pbs[bn], arm, name[c['name']], loc=True, rot=False)
    # Stager's constraints (several targets: stacked, each blended in by its share)
    axes = ['TRACK_X', 'TRACK_Y', 'TRACK_Z', 'TRACK_NEGATIVE_X', 'TRACK_NEGATIVE_Y', 'TRACK_NEGATIVE_Z']
    def ref(n):
        if n in name:
            return ('bone', name[n])
        bn = _bone_name(arm, n)
        if bn:
            return ('bone', bn)
        ob = bpy.data.objects.get(n)
        return ('object', ob) if ob else None
    for k in RIG['constraints']:
        d = ref(k['driven'])
        if d is None:
            continue
        owner = pbs[d[1]] if d[0] == 'bone' else d[1]
        total = 0.0
        for t, w in zip(k['targets'], k['weights']):
            r = ref(t)
            if r is None or w <= 0:
                continue
            total += w
            share = w / total
            if k['type'] == 'aim':
                c = owner.constraints.new('DAMPED_TRACK')
                c.track_axis = axes[k['aim']]
            elif k['type'] == 'scale':
                c = owner.constraints.new('COPY_SCALE')
            else:
                c = owner.constraints.new('CHILD_OF')
                lo_ = k['type'] in ('parent', 'point')
                ro_ = k['type'] in ('parent', 'orient')
                c.use_location_x = c.use_location_y = c.use_location_z = lo_
                c.use_rotation_x = c.use_rotation_y = c.use_rotation_z = ro_
                c.use_scale_x = c.use_scale_y = c.use_scale_z = False
            if r[0] == 'bone':
                c.target = arm
                c.subtarget = r[1]
                if c.type == 'CHILD_OF' and k['maintain']:
                    c.inverse_matrix = arm.pose.bones[r[1]].matrix.inverted()
            else:
                c.target = r[1]
                if c.type == 'CHILD_OF' and k['maintain']:
                    c.inverse_matrix = r[1].matrix_world.inverted()
            c.influence = share
    # set driven keys -> drivers with the keys as their curve
    chans = {'tx': ('location', 0), 'ty': ('location', 1), 'tz': ('location', 2), 'rx': ('rotation_euler', 0), 'ry': ('rotation_euler', 1),
             'rz': ('rotation_euler', 2), 'sx': ('scale', 0), 'sy': ('scale', 1), 'sz': ('scale', 2)}
    for sdk in RIG['sdks']:
        dn, da = sdk['driven'].rsplit('.', 1)
        rn, ra = sdk['driver'].rsplit('.', 1)
        if dn not in name or rn not in name:
            continue
        tb, sb = pbs[name[dn]], name[rn]
        if ra in chans:
            p, i = chans[ra]
            src = 'pose.bones["%s"].%s[%d]' % (sb, p, i)
        else:
            if ra not in pbs[sb]:
                pbs[sb][ra] = 0.0
            src = 'pose.bones["%s"]["%s"]' % (sb, ra)
        # Stager's channels: metres and degrees; the armature's: its own units (s per cm, so 100 s per metre) and radians
        unit_in = 100.0 * s if ra in ('tx', 'ty', 'tz') else (math.pi / 180.0 if ra in ('rx', 'ry', 'rz') else 1.0)
        unit_out = 100.0 * s if da in ('tx', 'ty', 'tz') else (math.pi / 180.0 if da in ('rx', 'ry', 'rz') else 1.0)
        if da in chans:
            p, i = chans[da]
            fc = tb.driver_add(p, i)
        else:
            if da not in tb:
                tb[da] = 0.0
            fc = tb.driver_add('["%s"]' % da)
        drv = fc.driver
        drv.type = 'AVERAGE'
        v = drv.variables.new()
        v.targets[0].id = arm
        v.targets[0].data_path = src
        for m in list(fc.modifiers):
            fc.modifiers.remove(m)
        for x, y in zip(sdk['dv'], sdk['v']):
            kp = fc.keyframe_points.insert(x * unit_in, y * unit_out)
            kp.interpolation = 'LINEAR'
        fc.extrapolation = 'CONSTANT'
    bpy.ops.object.mode_set(mode='POSE')
    print('Stager rig built: %d control bones, %d IK limbs, %d constraints, %d driven keys' % (len(name), len(RIG['iks']), len(RIG['constraints']), len(RIG['sdks'])))

build()
)PY";

static bool exportRigPy(App& app, const std::string& path, std::string& err, const char* builder) {
    const Scene& sc = app.scene;
    const int nC = (int)g_rig.controls.size();
    if (nC == 0 && g_constraints.empty()) { err = "There's no rig to export. Build one in the Rig Builder first."; return false; }
    if ((int)g_rigX.size() < nC) g_rigX.resize(nC);
    auto rest = [&](int n) { return n >= 0 && n < sc.nodeCount() ? sc.restWorld(n) : Mat4::identity(); };
    // bind-pose worlds of the controls (with their offset groups), parents in any order
    std::vector<Mat4> bw(nC, Mat4::identity());
    std::vector<char> done(nC, 0);
    std::function<void(int, int)> eval = [&](int i, int depth) {
        if (done[i] || depth > 64) return;
        const RigControl& c = g_rig.controls[i];
        const RigControlX& x = g_rigX[i];
        Mat4 pw = Mat4::identity();
        if (x.pad[0] > 0.5f && x.joint2 >= 0) pw = orthoNormal(rest(x.joint2));
        else if (c.parent >= 0 && c.parent < nC && c.parent != i) { eval(c.parent, depth + 1); pw = bw[c.parent]; }
        bw[i] = pw * ctrlZero(i) * c.bindLocal;
        done[i] = 1;
    };
    for (int i = 0; i < nC; i++) eval(i, 0);
    // what goes: not the face drivers, bends, hand settings or the spine's mid control
    std::vector<char> skip(nC, 0);
    std::set<int> spineMid;
    for (const RigSpineIK& sp : g_spineIKs) if (sp.mid >= 0) spineMid.insert(sp.mid);
    for (int i = 0; i < nC; i++) { const int k = g_rigX[i].kind; if (k == 3 || k == 5 || k == 6 || k == 7 || k == 9 || spineMid.count(i)) skip[i] = 1; }
    std::vector<std::string> name(nC);
    { std::set<std::string> used; for (int i = 0; i < nC; i++) { std::string n = mjSafe(g_rig.controls[i].name), u = n; int k = 2; while (used.count(u)) u = n + "_" + std::to_string(k++); used.insert(u); name[i] = u; } }
    auto keptParent = [&](int i) { int p = g_rig.controls[i].parent; int guard = 0; while (p >= 0 && p < nC && skip[p] && guard++ < 64) p = g_rig.controls[p].parent; return (p >= 0 && p < nC && !skip[p]) ? p : -1; };
    std::vector<int> order; std::vector<char> placed(nC, 0);
    std::function<void(int, int)> place = [&](int i, int depth) {
        if (placed[i] || depth > 64) return;
        const int p = keptParent(i);
        if (p >= 0) place(p, depth + 1);
        if (!placed[i]) { placed[i] = 1; order.push_back(i); }
    };
    for (int i = 0; i < nC; i++) place(i, 0);
    static const char* shapes[] = { "circle", "square", "box", "sphere", "circle", "diamond", "circle", "circle", "circle", "circle", "circle" };
    std::string js = "{\n\"name\": " + mjStr(mjSafe(sc.displayName.empty() ? std::string("character") : stemName(sc.displayName))) + ",\n\"controls\": [\n";
    bool first = true;
    for (int i : order) {
        if (skip[i]) continue;
        const RigControl& c = g_rig.controls[i];
        const RigControlX& x = g_rigX[i];
        const RigLook& lk = rigLook(i);
        const int p = keptParent(i);
        std::string parentBone = (x.pad[0] > 0.5f && x.joint2 >= 0 && x.joint2 < sc.nodeCount()) ? mjBare(sc.nodeNames[x.joint2]) : "";
        std::string bone, con;
        if (c.joint >= 0 && c.joint < sc.nodeCount()) {
            bone = mjBare(sc.nodeNames[c.joint]);
            con = c.ikUpper >= 0 ? "ik" : c.con == 1 ? "parent" : c.con == 2 ? "orient" : c.con == 3 ? "point" : "";
            if (x.kind == 4 && x.sub == 2) con = "parent";
        }
        const float scl = std::max({ std::fabs(lk.scl[0]), std::fabs(lk.scl[1]), std::fabs(lk.scl[2]), 0.05f });
        if (!first) js += ",\n";
        first = false;
        js += "{\"name\":" + mjStr(name[i]) + ",\"parent\":" + mjStr(p >= 0 ? name[p] : "") + ",\"parentBone\":" + mjStr(parentBone) +
              ",\"zero\":" + mjMatrix(bw[i]) + ",\"shape\":" + mjStr(shapes[std::clamp(c.shape, 0, 10)]) +
              ",\"color\":[" + mjNum(c.color[0]) + "," + mjNum(c.color[1]) + "," + mjNum(c.color[2]) + "],\"size\":" + mjNum(c.size * scl * 100.0f) +
              ",\"scale\":[" + mjNum(lk.scl[0] / scl) + "," + mjNum(lk.scl[1] / scl) + "," + mjNum(lk.scl[2] / scl) + "],\"axis\":" + std::to_string(std::clamp(c.axis, 0, 2)) +
              ",\"bone\":" + mjStr(bone) + ",\"con\":" + mjStr(con) + "}";
    }
    js += "\n],\n\"iks\": [\n";
    first = true;
    for (int i = 0; i < nC; i++) {
        const RigControl& c = g_rig.controls[i];
        if (skip[i] || c.ikUpper < 0 || c.ikLower < 0 || c.joint < 0) continue;
        const RigControlX& x = g_rigX[i];
        std::string fk = "[";
        for (int k = 0; k < 3; k++) { if (k) fk += ","; fk += mjStr(x.fk[k] >= 0 && x.fk[k] < nC && !skip[x.fk[k]] ? name[x.fk[k]] : ""); }
        fk += "]";
        if (!first) js += ",\n";
        first = false;
        js += "{\"ctrl\":" + mjStr(name[i]) + ",\"upper\":" + mjStr(mjBare(sc.nodeNames[c.ikUpper])) + ",\"lower\":" + mjStr(mjBare(sc.nodeNames[c.ikLower])) +
              ",\"end\":" + mjStr(mjBare(sc.nodeNames[c.joint])) + ",\"pole\":" + mjStr(c.pole >= 0 && c.pole < nC && !skip[c.pole] ? name[c.pole] : "") +
              ",\"fk\":" + fk + ",\"ikfk\":" + mjNum(std::clamp(x.ikfk, 0.0f, 1.0f)) + "}";
    }
    js += "\n],\n\"spines\": [\n";
    first = true;
    for (const RigSpineIK& sp : g_spineIKs) {
        if (sp.hips < 0 || sp.chest < 0 || sp.hips >= nC || sp.chest >= nC || sp.joints.size() < 3) continue;
        std::string jl = "[";
        for (size_t k = 1; k + 1 < sp.joints.size(); k++) { if (k > 1) jl += ","; jl += mjStr(sp.joints[k] >= 0 ? mjBare(sc.nodeNames[sp.joints[k]]) : ""); }
        jl += "]";
        if (!first) js += ",\n";
        first = false;
        js += "{\"hips\":" + mjStr(name[sp.hips]) + ",\"chest\":" + mjStr(name[sp.chest]) + ",\"joints\":" + jl + "}";
    }
    // constraints and driven keys refer to things by their Maya names
    auto refName = [&](const RigRef& r) -> std::string {
        if (r.kind == 0) return mjBare(r.name);
        if (r.kind == 1) { for (int i = 0; i < nC; i++) if (std::strcmp(g_rig.controls[i].name, r.name) == 0) return name[i]; return mjSafe(r.name); }
        if (r.kind == 2) return mjSafe(r.name);
        return "";
    };
    static const char* ctype[5] = { "parent", "point", "orient", "scale", "aim" };
    js += "\n],\n\"constraints\": [\n";
    first = true;
    for (const RigConstraint& c : g_constraints) {
        if (!c.on || c.type < 0 || c.type > 4 || c.nT <= 0) continue;
        std::string tl = "[", wl = "[";
        for (int t = 0; t < c.nT && t < 4; t++) { if (t) { tl += ","; wl += ","; } tl += mjStr(refName(c.tgt[t])); wl += mjNum(c.w[t]); }
        tl += "]"; wl += "]";
        if (!first) js += ",\n";
        first = false;
        js += "{\"type\":" + mjStr(ctype[c.type]) + ",\"driven\":" + mjStr(refName(c.driven)) + ",\"targets\":" + tl + ",\"weights\":" + wl +
              ",\"maintain\":" + std::to_string(c.maintain) + ",\"aim\":" + std::to_string(std::clamp(c.aimAxis, 0, 5)) + ",\"up\":" + std::to_string(std::clamp(c.upAxis, 0, 5)) + "}";
    }
    auto sdkRef = [&](const std::string& stored) -> std::string {
        std::string obj, a; splitChan(stored, obj, a);
        if (a == "ikfk") a = "ikFk";
        if (obj.rfind("ctrlname:", 0) == 0) {
            const std::string nm = obj.substr(9);
            for (int i = 0; i < nC; i++) if (nm == g_rig.controls[i].name) return name[i] + "." + a;
            return mjSafe(nm) + "." + a;
        }
        if (obj.rfind("mesh:", 0) == 0) { const int i = std::atoi(obj.c_str() + 5); if (i >= 0 && i < (int)sc.meshes.size()) return mjSafe(sc.meshes[i].name) + "." + a; }
        return "";
    };
    js += "\n],\n\"sdks\": [\n";
    first = true;
    for (const RigSDK& s : g_sdks) {
        if (!s.on || s.n == 0) continue;
        const std::string d = sdkRef(s.driver), t = sdkRef(s.driven);
        if (d.empty() || t.empty()) continue;
        std::string dv = "[", v = "[";
        for (int k = 0; k < s.n; k++) { if (k) { dv += ","; v += ","; } dv += mjNum(s.dv[k]); v += mjNum(s.v[k]); }
        if (!first) js += ",\n";
        first = false;
        js += "{\"driver\":" + mjStr(d) + ",\"driven\":" + mjStr(t) + ",\"dv\":" + dv + "],\"v\":" + v + "]}";
    }
    js += "\n],\n\"joints\": [";
    first = true;
    for (const Joint& j : sc.joints) {
        if (j.owner < 0 || j.node < 0) continue;
        if (!first) js += ",";
        first = false;
        js += mjStr(mjBare(j.name));
    }
    // the joints' rest positions (cm, Y up): Blender fits Stager's space onto its armature with them
    js += "],\n\"jointPos\": {";
    first = true;
    for (const Joint& j : sc.joints) {
        if (j.owner < 0 || j.node < 0) continue;
        const Vec3 p = rest(j.node).translation() * 100.0f;
        if (!first) js += ",";
        first = false;
        js += mjStr(mjBare(j.name)) + ":[" + mjNum(p.x) + "," + mjNum(p.y) + "," + mjNum(p.z) + "]";
    }
    js += "}\n}";
    std::string tpl = builder;
    const size_t at = tpl.find("@RIG_JSON@");
    tpl.replace(at, 10, js);
    FILE* f = _wfopen(toWide(path).c_str(), L"wb");
    if (!f) { err = "Couldn't write " + path; return false; }
    fwrite(tpl.data(), 1, tpl.size(), f);
    fclose(f);
    return true;
}

void exportMayaRigDialog(App& app) {
    std::string p = saveFileDialog(app.hwnd, L"Maya Python script (*.py)\0*.py\0", L"py", stemName(app.scene.path.empty() ? std::string("character") : app.scene.path) + "_MayaRig.py");
    if (p.empty()) return;
    std::string err;
    if (exportRigPy(app, p, err, kMayaBuilder))
        app.message = "Saved the Maya rig builder:\n" + p +
                      "\n\nIn Maya: import the character first (File > Export > Character from Stager, or its own FBX - same joint names),\n"
                      "then Script Editor > File > Source Script... and pick this file. It builds <name>_rig: the controls in zeroed\n"
                      "offset groups, FK on the joints, IK limbs with poles and an ikFk switch, the spine, your constraints and driven keys.";
    else app.message = "Could not export the Maya rig:\n\n" + err;
}

void exportBlenderRigDialog(App& app) {
    std::string p = saveFileDialog(app.hwnd, L"Blender Python script (*.py)\0*.py\0", L"py", stemName(app.scene.path.empty() ? std::string("character") : app.scene.path) + "_BlenderRig.py");
    if (p.empty()) return;
    std::string err;
    if (exportRigPy(app, p, err, kBlenderBuilder))
        app.message = "Saved the Blender rig builder:\n" + p +
                      "\n\nIn Blender: import the character first (File > Import > FBX - Stager's Character export or its own FBX),\n"
                      "then the Scripting workspace > Open this file > Run Script. It adds the controls as bones (CTRL_...) with custom\n"
                      "shapes, FK and IK (an ikFk property on each IK control), the spine, your constraints and driven keys (as drivers).";
    else app.message = "Could not export the Blender rig:\n\n" + err;
}
