Stager 1.1 is a big update: a rebuilt renderer with real subsurface scattering and a denoiser, a full rigging toolkit with Maya-style controls, and many workflow fixes.

## Install
Download **StagerSetup.exe** below and run it. It installs over 1.0, so there's nothing to uninstall first. Windows may say "Windows protected your PC" because the installer isn't code-signed: click **More info → Run anyway**.

Requirements: 64-bit Windows 10 or 11 and a DirectX 11 GPU (Intel Iris Xe and up).

## Highlights

**Rendering**
- Physically based subsurface scattering, in both renderers. The ray tracer uses a true random walk, as in Arnold, Cycles and Marmoset, and real-time uses pre-integrated scattering. Scatter Depth is in real millimetres.
- Denoiser (Intel Open Image Denoise) on the GPU or CPU, which keeps fine detail.
- Ray-traced textures at full resolution, up to 8K, so normal-map pores and wrinkles stay sharp.
- Marmoset-style materials: Specular reflectivity, fuzz, scatter and translucency maps, detail normals, and hair melanin.
- Camera colour correction, multi-scale bloom, lens flares with ghosts, halos and streaks, and bokeh shapes.
- TIFF and DDS textures.

**Renders**
- Renders look through their own **Render camera**, locked when the render starts. You can orbit or switch cameras in the viewport and the render isn't affected.
- Ray-traced stills and videos build up without freezing the app, with progress shown and a Cancel (Esc) button in the viewport.
- The ray tracer gets ready in the background as soon as Stager opens.

**Rigging**
- Rig builder: guides, modules, IK/FK arms and legs, spaces, foot roll, hand switch controls, twist and corrective joints, and Quick auto-rig controls.
- Rig a character's **own skeleton** (Mixamo, Unreal, HumanIK) without guides, keeping its own skin.
- Automatic heat-map skinning tuned against a hand-made skin. Clothes, hair and eyes copy the body's weights, on many meshes at once.
- Maya-style multi-editing: rotate several controls at once (picked fingers curl joint by joint), edit attributes on many controls together, and Zero or Key everything picked.
- Inbetweening, Curves, Constraints, Set Driven Key, mocap retargeting, and Unreal Control Rig export.

**Workflow**
- Process tabs (Stage, Model, UV, Shade, Rig, Animate, Render) and a compact, Toolbag-style layout.
- Scenes save how you left them: the view and camera, export settings and rig builder options.
- Preset lights are ordinary lights: move, rotate, scale and rename them. **H** hides anything picked and **Shift+H** shows everything.
- UV pins, optimize that keeps borders, and layout along U or V. Per-mesh normals (As imported, Soft, Auto).

The full list of changes is in **CHANGELOG.md** (also installed next to Stager).
