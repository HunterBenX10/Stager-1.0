# Stager -> Unreal Control Rig builder
# Made by Stager (File > Export > Unreal Control Rig). Run it in Unreal 5.x:
#   Tools > Execute Python Script... (the Python Editor Script Plugin and Control Rig are on by default)
# It makes a Control Rig for your skeletal mesh with Stager's controls: the same names, shapes, colours
# and hierarchy, FK controls driving their bones, IK limbs (Basic IK with a pole), and an IK/FK switch
# on each IK handle (a 0..1 float control: 1 IK, 0 FK).
#
# 1. Import the character into Unreal first (the same FBX you rigged in Stager).
# 2. Set SKELETAL_MESH below to its path (right-click the asset > Copy Reference, keep the part in quotes),
#    or select the skeletal mesh in the Content Browser and leave it empty.
SKELETAL_MESH = ""
RIG_PATH = ""          # where the Control Rig goes; empty: next to the mesh, named <mesh>_CtrlRig
SHAPE_SCALE = 1.0      # make every control shape bigger or smaller

import json
import math
import unreal

RIG = json.loads(r"""@RIG_JSON@""")


def log(msg):
    unreal.log("[Stager] " + msg)


# --- the mesh and a new Control Rig for it -------------------------------------------------------
def find_mesh():
    if SKELETAL_MESH:
        m = unreal.load_asset(SKELETAL_MESH)
        if m:
            return m
    for a in unreal.EditorUtilityLibrary.get_selected_assets():
        if isinstance(a, (unreal.SkeletalMesh, unreal.Skeleton)):
            return a
    raise RuntimeError("Set SKELETAL_MESH at the top of the script, or select the skeletal mesh in the Content Browser.")


mesh = find_mesh()
factory = unreal.ControlRigBlueprintFactory
rig = factory.create_control_rig_from_skeletal_mesh_or_skeleton(selected_object=mesh)
if RIG_PATH:
    unreal.EditorAssetLibrary.rename_asset(rig.get_path_name(), RIG_PATH)
hierarchy = rig.hierarchy
hc = hierarchy.get_controller()
log("Control Rig: " + rig.get_path_name())


def bone_key(name):
    return unreal.RigElementKey(type=unreal.RigElementType.BONE, name=name)


def ctrl_key(name):
    return unreal.RigElementKey(type=unreal.RigElementType.CONTROL, name=name)


bones = set(str(k.name) for k in hierarchy.get_bones())


def bone_global(name):
    return hierarchy.get_global_transform(bone_key(name), True)


# --- Stager space -> this skeleton's space ---------------------------------------------------------
# Stager is Y-up metres; Unreal is Z-up centimetres with its own handedness. Rather than guess what the
# importer did, try every axis swap / flip and keep the one that lands Stager's joints on these bones.
pairs = [(j["pos"], bone_global(j["name"]).translation) for j in RIG["joints"] if j["name"] in bones]
if len(pairs) < 3:
    raise RuntimeError("The rig's joints weren't found on this skeleton (is it the same character?).")


def candidates():
    for perm in ((0, 1, 2), (0, 2, 1), (1, 0, 2), (1, 2, 0), (2, 0, 1), (2, 1, 0)):
        for sx in (1, -1):
            for sy in (1, -1):
                for sz in (1, -1):
                    yield perm, (sx, sy, sz)


def apply_map(m, p):
    perm, sg = m
    return [p[perm[0]] * sg[0], p[perm[1]] * sg[1], p[perm[2]] * sg[2]]


best = None
for m in candidates():
    P = [apply_map(m, a) for a, _ in pairs]
    Q = [[b.x, b.y, b.z] for _, b in pairs]
    pc = [sum(p[k] for p in P) / len(P) for k in range(3)]
    qc = [sum(q[k] for q in Q) / len(Q) for k in range(3)]
    num = sum(sum((q[k] - qc[k]) * (p[k] - pc[k]) for k in range(3)) for p, q in zip(P, Q))
    den = sum(sum((p[k] - pc[k]) ** 2 for k in range(3)) for p in P) or 1e-9
    s = num / den
    if s <= 0:
        continue
    t = [qc[k] - s * pc[k] for k in range(3)]
    err = sum(sum((s * p[k] + t[k] - q[k]) ** 2 for k in range(3)) for p, q in zip(P, Q))
    if best is None or err < best[0]:
        best = (err, m, s, t)
_, MAP, SCALE, OFFSET = best
log("Stager -> Unreal: axes %s signs %s, scale %.2f (fit error %.3f cm)" % (MAP[0], MAP[1], SCALE, math.sqrt(best[0] / len(pairs))))


def to_ue(p):
    q = apply_map(MAP, p)
    return unreal.Vector(q[0] * SCALE + OFFSET[0], q[1] * SCALE + OFFSET[1], q[2] * SCALE + OFFSET[2])


# --- shapes from Unreal's own library ---------------------------------------------------------------
shape_names = []
try:
    lib = unreal.load_asset("/ControlRig/Controls/DefaultGizmoLibrary")
    shape_names = [str(s.shape_name) for s in lib.get_editor_property("shapes")]
except Exception:
    pass


def pick_shape(words):
    for w in words:
        for n in shape_names:
            if n.lower() == w.lower():
                return n
    for w in words:
        for n in shape_names:
            if w.split("_")[0].lower() in n.lower():
                return n
    return words[0]


SHAPES = {
    "circle": pick_shape(["Circle_Thin", "Circle_Thick", "Circle"]),
    "square": pick_shape(["Square_Thin", "Square_Thick", "Square"]),
    "box": pick_shape(["Box_Thin", "Box_Thick", "Box"]),
    "sphere": pick_shape(["Sphere_Solid", "Sphere"]),
    "arrows": pick_shape(["Arrow4_Thin", "Arrow4_Thick", "Arrow4", "Arrow"]),
    "diamond": pick_shape(["Sphere_Solid", "Diamond_Thin", "Diamond"]),   # poles: solid spheres, like the UE5 Manny rig
    "cross": pick_shape(["Cross_Thin", "Cross"]),
    "target": pick_shape(["Circle_Thin", "Circle"]),
}


def axis_rotation(axis):
    # the flat shapes lie across this local axis (0 X, 1 Y, 2 Z); Unreal's lie across Z
    if axis == 0:
        return unreal.Rotator(0.0, 90.0, 0.0)
    if axis == 1:
        return unreal.Rotator(90.0, 0.0, 0.0)
    return unreal.Rotator(0.0, 0.0, 0.0)


# --- controls --------------------------------------------------------------------------------------
made = {}
for c in RIG["controls"]:
    name = c["name"]
    s = unreal.RigControlSettings()
    s.animation_type = unreal.RigControlAnimationType.ANIMATION_CONTROL
    s.control_type = unreal.RigControlType.EULER_TRANSFORM
    s.display_name = name
    s.shape_visible = True
    s.shape_name = SHAPES.get(c["shape"], SHAPES["circle"])
    s.shape_color = unreal.LinearColor(c["color"][0], c["color"][1], c["color"][2], 1.0)
    # where it starts: on its bone (FK, IK end), else where it was in Stager
    if c["bone"] and c["bone"] in bones:
        g = bone_global(c["bone"])
    else:
        g = unreal.Transform(location=to_ue(c["pos"]), rotation=unreal.Rotator(0, 0, 0), scale=[1, 1, 1])
    # under its parent control, or riding on a bone
    parent = unreal.RigElementKey()
    pg = unreal.Transform()
    if c["parentType"] == "Control" and c["parent"] in made:
        parent = ctrl_key(c["parent"])
        pg = hierarchy.get_global_transform(parent, True)
    elif c["parentType"] == "Bone" and c["parent"] in bones:
        parent = bone_key(c["parent"])
        pg = bone_global(c["parent"])
    offset = g.make_relative(pg)
    size = max(0.05, c["size"] * SCALE * SHAPE_SCALE / 50.0)
    sc = c.get("scale", [1, 1, 1])
    shape_xf = unreal.Transform(location=[0, 0, 0], rotation=axis_rotation(c["axis"]), scale=[size * sc[0], size * sc[1], size * sc[2]])
    value = unreal.RigHierarchy.make_control_value_from_euler_transform(unreal.EulerTransform())
    key = hc.add_control(name, parent, s, value, offset, shape_xf)
    made[name] = key

# IK / FK switches: a 0..1 float under each IK handle (1 IK, 0 FK)
for ik in RIG["iks"]:
    s = unreal.RigControlSettings()
    s.animation_type = unreal.RigControlAnimationType.ANIMATION_CONTROL
    s.control_type = unreal.RigControlType.FLOAT
    s.display_name = ik["switch"]
    s.shape_visible = False
    try:
        s.minimum_value = unreal.RigHierarchy.make_control_value_from_float(0.0)
        s.maximum_value = unreal.RigHierarchy.make_control_value_from_float(1.0)
        s.limit_enabled = [unreal.RigControlLimitEnabled(True, True)]
    except Exception:
        pass
    k = hc.add_control(ik["switch"], ctrl_key(ik["ctrl"]), s, unreal.RigHierarchy.make_control_value_from_float(ik["ikfk"]))
    try:
        hierarchy.set_control_value(k, unreal.RigHierarchy.make_control_value_from_float(ik["ikfk"]), unreal.RigControlValueType.INITIAL)
    except Exception:
        pass

# --- the Forward Solve graph ------------------------------------------------------------------------
graph = rig.get_controller_by_name("RigVMModel") or rig.get_controller()
begin = None
for n in graph.get_graph().get_nodes():
    if "BeginExecution" in str(n.get_name()) or "Forward" in str(n.get_node_title()):
        begin = n.get_name()
        break
if begin is None:
    begin = graph.add_unit_node_from_struct_path("/Script/ControlRig.RigUnit_BeginExecution", "Execute", unreal.Vector2D(0, 0), "BeginExecution").get_name()

EXEC = None
last = [begin]
col = [0]


def exec_pin(node):
    global EXEC
    if EXEC is None:
        for p in ("ExecuteContext", "ExecutePin"):
            try:
                if graph.get_graph().find_pin(node + "." + p):
                    EXEC = p
                    break
            except Exception:
                pass
        EXEC = EXEC or "ExecuteContext"
    return node + "." + EXEC


def unit(struct, title):
    col[0] += 1
    n = graph.add_unit_node_from_struct_path("/Script/ControlRig." + struct, "Execute", unreal.Vector2D(400 * (col[0] % 6 + 1), 300 * (col[0] // 6)), title)
    return n.get_name()


def chain(node):
    graph.add_link(exec_pin(last[0]), exec_pin(node))
    last[0] = node


def item(node, pin, kind, name):
    graph.set_pin_default_value(node + "." + pin + ".Type", kind, False)
    graph.set_pin_default_value(node + "." + pin + ".Name", name, False)


def get_global(kind, name):
    g = unit("RigUnit_GetTransform", "Get_" + name)
    item(g, "Item", kind, name)
    graph.set_pin_default_value(g + ".Space", "GlobalSpace", False)
    return g


def get_float(name):
    g = unit("RigUnit_GetControlFloat", "Get_" + name)
    graph.set_pin_default_value(g + ".Control", name, False)
    return g


# FK: each control drives its bone (parents first, so the chain follows)
for c in RIG["controls"]:
    if not c["bone"] or c["bone"] not in bones or c["con"] in ("", "ik"):
        continue
    g = get_global("Control", c["name"])
    if c["con"] == "parent":
        s = unit("RigUnit_SetTransform", "Set_" + c["bone"])
        graph.add_link(g + ".Transform", s + ".Value")
    elif c["con"] == "orient":
        s = unit("RigUnit_SetRotation", "SetRot_" + c["bone"])
        graph.add_link(g + ".Transform.Rotation", s + ".Value")
    else:
        s = unit("RigUnit_SetTranslation", "SetPos_" + c["bone"])
        graph.add_link(g + ".Transform.Translation", s + ".Value")
    item(s, "Item", "Bone", c["bone"])
    graph.set_pin_default_value(s + ".Space", "GlobalSpace", False)
    graph.set_pin_default_value(s + ".bPropagateToChildren", "True", False)
    chain(s)


def local_axis(a, b):
    # the axis of bone a (in its own space) pointing at b
    ga, gb = bone_global(a), bone_global(b)
    d = ga.inverse_transform_location(gb.translation)
    v = [d.x, d.y, d.z]
    k = max(range(3), key=lambda i: abs(v[i]))
    out = [0.0, 0.0, 0.0]
    out[k] = 1.0 if v[k] > 0 else -1.0
    return unreal.Vector(out[0], out[1], out[2]), k


# IK: Basic IK on top of the FK pose, weighted by the switch (so 0 leaves the FK pose)
for ik in RIG["iks"]:
    if not all(b in bones for b in (ik["upper"], ik["lower"], ik["end"])):
        continue
    eff = get_global("Control", ik["ctrl"])
    sw = get_float(ik["switch"])
    n = unit("RigUnit_TwoBoneIKSimplePerItem", "IK_" + ik["ctrl"])
    item(n, "ItemA", "Bone", ik["upper"])
    item(n, "ItemB", "Bone", ik["lower"])
    item(n, "EffectorItem", "Bone", ik["end"])
    graph.add_link(eff + ".Transform", n + ".Effector")
    prim, k = local_axis(ik["upper"], ik["lower"])
    graph.set_pin_default_value(n + ".PrimaryAxis", "(X=%f,Y=%f,Z=%f)" % (prim.x, prim.y, prim.z), False)
    if ik["pole"]:
        pg = get_global("Control", ik["pole"])
        graph.add_link(pg + ".Transform.Translation", n + ".PoleVector")
        graph.set_pin_default_value(n + ".PoleVectorKind", "Location", False)
        # the bend side: the pole's direction from the upper bone, as one of its axes
        ga = bone_global(ik["upper"])
        d = ga.inverse_transform_location(hierarchy.get_global_transform(ctrl_key(ik["pole"]), True).translation)
        v = [d.x, d.y, d.z]
        v[k] = 0.0
        j = max(range(3), key=lambda i: abs(v[i]))
        sec = [0.0, 0.0, 0.0]
        sec[j] = 1.0 if v[j] > 0 else -1.0
        graph.set_pin_default_value(n + ".SecondaryAxis", "(X=%f,Y=%f,Z=%f)" % tuple(sec), False)
    graph.add_link(sw + ".FloatValue", n + ".Weight")
    graph.set_pin_default_value(n + ".bPropagateToChildren", "True", False)
    chain(n)
    # the end bone turns with the IK handle, by the same weight
    r = unit("RigUnit_SetRotation", "IKRot_" + ik["end"])
    item(r, "Item", "Bone", ik["end"])
    graph.set_pin_default_value(r + ".Space", "GlobalSpace", False)
    graph.add_link(eff + ".Transform.Rotation", r + ".Value")
    graph.add_link(sw + ".FloatValue", r + ".Weight")
    graph.set_pin_default_value(r + ".bPropagateToChildren", "True", False)
    chain(r)

try:
    unreal.BlueprintEditorLibrary.compile_blueprint(rig)
except Exception:
    pass
try:
    rig.recompile_vm()
except Exception:
    pass
unreal.EditorAssetLibrary.save_loaded_asset(rig)
log("Done: %d controls, %d IK limbs. Open %s" % (len(made), len(RIG["iks"]), rig.get_path_name()))
