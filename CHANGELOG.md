# Changelog (Stager)

## 1.1 - 2026-12-06

- **Simulate tab**: physics, cloth and colliders now have their own step (Stage, Model, UV, Shade, Rig, Animate, Simulate, Render). The Physics panel lives there, and colliders show when you open it.
- **Body colliders like Unreal's Physics Asset**: characters from Quick rig or Rig builder get one capsule per body part (hips, belly, mid, chest, neck, head, upper arm, forearm, hand, thigh, shin, foot); there are no clavicle, finger or twist capsules. That's 18 instead of about 40. Each capsule is fitted to the skin it carries and sits just inside it instead of puffing out like padding, so cloth rests on the character's real shape.
- Colliders are drawn in a soft, desaturated blue you can see through, with a light outline on each capsule so overlapping ones stay readable.

- Pivots for every character and group: Pivot > Edit (D / Insert) now works on added characters (not only the first) and on groups too; Reset puts it back (a character's feet, a group's middle). Saved with the scene.
- Picking anything in the Scene list or viewport lets go of a picked rig control (like Maya), so the gizmo, pivot editing and the timeline's keys follow what you just picked.

- Cameras in the Scene list: clicking one picks it (it highlights) and lets go of any picked rig control, so the timeline and Graph editor show the camera's keys (shake included) instead of the control's.
- A locked camera says so when you try to orbit, pan or zoom it, and where to unlock it.

- IK / FK like a Maya rig: arms, legs and the spine keep each set's own pose and keys - switching only changes which set drives. **Match … to this pose** snaps the hidden set onto what you see (keyed when animated or Auto key is on); *Match when switching* brings back snapping on every switch. The spine's match is exact now (FK takes the joints' places too; IK solves the mid back instead of resetting it).
- Euler filter (Maya's) on every rotation key: of a turn's two sets of angles, the one nearest the neighbouring keys is kept, so keys never jump to the other solution and the frames between never spin.
- Rig controls show **Translate / Rotate / Scale** (0 at the bind pose, in the control's rotate order) at the top of their Properties - type or drag to pose, Auto key keys them. The drawing's own transform is open under Look > Shape transform.
- Skinning: the pelvis fades out above the waist into the first two spine joints, so the hips control no longer drags the belly and lower back (checked against Jigsaw's hand-made skin: pelvis, spine_01 and spine_02 now own almost exactly what they do there).
- Rebind skin follows the character until you set it: on for a character with no skin yet, off for one that came skinned (a rig from Maya, Unreal, Mixamo keeps its weights).

- Depth of field in ray traced renders: a real lens - rays start across the aperture (from the f-stop and focal length, in real metres) and meet on the focus plane, so out-of-focus areas blur like a camera, with the bokeh in the chosen blade shape. Same Camera > Depth of field settings as real time (focus on the model, a distance, or a picked point).

- Rigging: rotating several picked controls turns every one of them, parents first, so a picked finger (or several fingers) curls joint by joint like in Maya. Moving still leaves children to their picked parent.
- Automatic skinning (heat map) tuned against Jigsaw's hand-made skin - about 30% closer around the pelvis and hips, and much closer along the arms and thighs:
  - a skeleton's top carrier (Unreal's root on the floor, an armature / reference joint) no longer takes skin through the crotch;
  - corrective joints that come with the skeleton (hip, knee, pec, delt, elbow, wrist _cor joints) get their own patch of skin, as hand-made rigs have;
  - on Unreal-style limbs the twist joints carry the whole upper arm / thigh, the last one down to the elbow / knee.

- Skin weights: "Copy weights from <body>" works on every picked mesh at once (Shift / Ctrl-click them in the Scene list), skinned or not.
- Quick auto-rig: the right clavicle's arrow points out along the collarbone like the left one.
- The ray tracer's background preparation runs at low priority, so it no longer causes frame-rate dips while you work.

- Rig builder, its own skeleton: the file's skin is kept exactly as it is by default (Rebind skin is now off by default - tick it to have Stager redo the weights). Meshes with no skin yet still copy the body's.

- Fixed: Rebind skin (Build rig on its own skeleton) could leave every mesh unskinned and detached from the character ("No character on the stage"). The body is found before unbinding, meshes stay part of their character throughout, and any skinned mesh always counts as part of its character.

- Rig builder: "Its own skeleton" builds straight from the character's joints (Mixamo, Unreal, HumanIK, a skeleton the Rig builder made) - no more "Place the guides first". Works with both control styles, Quick auto-rig included. Guides are only asked for when building a new skeleton.

- Renders look through their own camera, like Marmoset: Render > Output > Camera picks it (Current view, a saved camera or one from the file). It's locked when the render starts - orbit, switch cameras or look around in the viewport meanwhile and the render isn't affected (camera keys and cuts still play). Saved with the scene.
- While a render runs, a bar at the top of the viewport shows its progress with Cancel (or Esc).

- Ray tracing starts faster: getting the textures ready for it (resizing them into the ray tracer's texture array) now runs on every CPU core with a much quicker loop.

- The camera you're looking through no longer takes your clicks: its icon (which sat at your own eye and could land anywhere on screen) and frustum aren't drawn, and its row shows the "Viewing" tag without looking selected.
- Characters have an eye in the Scene list: hides / shows all their meshes. "Show all" no longer brings back deleted meshes.

- Ray-traced renders (Still and video) no longer freeze Stager: samples are added a batch per frame (sized to keep the window responsive), the progress bar shows samples, and Cancel works mid-frame. The viewport shows real time while a render runs.

- Meshes removed by undo (or deleted) are really gone now: they were still drawn and ray traced while hidden from the Scene list, which could leave invisible duplicates over the real mesh. The status bar counts only meshes that exist.

- Wireframe on shaded now shows over ray-traced renders too (hidden behind surfaces, X-ray option respected).

- Ray-traced subsurface: light under the skin only comes back out through the same material - it bounces off eyeballs in their sockets and hair sunk into the scalp instead of leaking out there (the smeared glow round the eyes and the hairline).

- Saving a scene now keeps how you left the app too: the view (where the camera is, which camera you're looking through, orthographic, camera lock, frame aspect, turntable, viewport icons, fast ray-traced preview), every export setting (size, range, format, quality, turntable, seamless loop, folder, name, loops) and the Rig builder's options (correctives, keep weights, control style, clothes copy, rebind, symmetry, guide size, bind skin, its own skeleton). Stored as named entries, so future versions can add more without breaking older scenes.

- Ray traced: no more ghost copies of the image for a moment when the camera starts moving (the fast preview's smaller image was being read at full size).

- The ray tracer gets ready in the background as soon as Stager opens, so switching to Ray traced is instant. If you switch before it's ready, a clear message in the middle of the viewport says so (it shows real time meanwhile).
- Scene list: fold arrows close again (a click on the arrow was being taken by the row). The sky is just "Sky" - rename it (double-click / F2), and the HDRI's file name is in its tooltip, or on the row via right-click > Show sky file name.

- Compact layout (on by default; Preferences > Interface): Toolbag-style dense panels - smaller text, tight padding, scene rows edge to edge.
- Ray tracer keeps 8K maps at 8K when the GPU has room (was 4K max).

- Fewer material presets: one Skin and one Glass (no separate stylized / dark skin, lips, eye, water or crystal presets - old scenes using them still load).
- Stylized render: Skin materials get a painted-skin look automatically - a softer light-to-shade edge, a warm band where light meets shadow, shadows tinted by the Scatter Color.

- Subsurface scattering rebuilt in both renderers - light now really travels under the surface instead of a colour wash on top:
  - Ray traced: a true random walk (as Arnold / Cycles / Marmoset). Light enters, scatters inside the object with each colour's own distance (Scatter Depth x Scatter Color) and comes back out elsewhere - thin ears and nostrils glow, pores soften.
  - Real time: pre-integrated scattering from a real diffusion profile, by the surface's curvature and the actual mm - light bleeds past the terminator and into shadow edges, more round the nose, ears and lips than across the forehead; fine normal-map detail melts in red and stays crisp in blue.
  - Scatter Depth is real millimetres now, up to 50 mm. The Skin preset uses 3 mm.
  - New presets: Jade, Wax / soap.

- Ray traced renders are much sharper: textures used to be shrunk to 1024 px (or 512/256 in busy scenes) for the ray tracer, which wiped out normal-map pores and wrinkles. They now keep their full size up to 4K, stepping down only if your GPU memory would run short.
- Denoiser keeps fine detail: it now follows the colour and normal guides exactly instead of softening them first.

- Lights: scene setups now give you ordinary lights - move, rotate, scale (= light size), rename, retype and delete them like any other object. Older scenes get a "Make lights editable" button in Lighting.
- Rotate and scale gizmos now work on lights.
- H hides whatever is picked: every Shift-picked mesh, a whole character, a group, or lights. Shift+H shows everything again, lights included.
- Clicking empty space now clears a camera selection (a camera made from the current view no longer puts a giant gizmo over the viewport that ate every click).
- Seamless loop and 360 turntable are off by default.

- Ray tracing: no more dark bands on curved low-poly areas (ear rims, nostrils, jaw). Rays now leave from the smooth surface the normals describe (the shadow terminator fix Blender and Arnold use), and a bounce that dips under the flat triangle at a grazing angle is mirrored back up instead of ending the path.
- Ray traced viewport: "Fast while moving" (on) - half resolution and 2 bounces while the camera moves, full quality a moment after it stops; renders always full quality. The denoise refreshes at every doubling of samples after 64.

- Denoiser (High quality): the albedo and normal guides are denoised first and the main pass told they're clean (OIDN's recommended setup), so fine texture, pore and normal-map detail survives instead of being smoothed away.
- Skin presets set up as in Marmoset: Skin (Subsurface 1 mm orange-red scatter, Specular reflectivity 0.04 with a cool tint and full Fresnel, light fuzz masked by gloss, translucency), plus Skin (stylized), Skin (dark) and Lips.

- Textures: TIFF (8 and 16-bit), DDS and JPEG XR load directly - anything the built-in reader can't open goes through Windows' own image decoder (also HEIF / WebP where Windows has the codec). Works for texture slots, FBX-embedded and FBX-linked textures and UDIM sets; the texture file dialog lists them.

- Camera > Color: Brightness, Contrast, Saturation, Hue, Temperature, Tint for the final image (as Marmoset's camera colour), each with a reset arrow; in renders too.
- Bloom rebuilt: a soft multi-scale glow from blurred copies of the image (it was a small ring of taps), with Bloom size and Bloom color.
- Lens flare controls: Ghosts (0-8), Ghost spacing, Chromatic, Halo, Streaks (None / One / Cross / 6-star / 8-star) with amount, length and angle, Flare tint.
- Depth of field: Bokeh shape - Round or a 5-9 (3-12) blade aperture, Blade rotation, Roundness.

- Ray tracing: detail normals (Surface > Detail normal: the tiling map, strength, flip Y and its mask) now show in ray traced renders too - the path tracer used to ignore them.

- Process tabs across the menu bar (Blender-style): Stage, Model, UV, Shade, Rig, Animate, Render - each opens only the panels for that step (Stage: scene, materials, lighting, camera; Model: modeling, materials; UV: UV editor; Shade: materials, lighting; Rig: rigging; Animate: graph, sequencer, physics, camera; Render: render, lighting, camera). Right-click a tab to reset its layout; the Window menu still opens any panel.

- Subsurface Scattering laid out like Marmoset's: Scatter Map, Scatter, Scatter Depth in mm (1 mm for skin), Scatter Color, Fuzz Map, Fuzz, Fuzz Color, Mask Fuzz with Gloss (no fuzz on glossy lips / eyes), Use Translucency, Mask, Use Albedo Alpha (the base map's alpha masks the scatter) and Invert. Real time and ray traced.
- Reflectivity > Specular (Marmoset's specular workflow): Intensity and its colour set the reflectance head-on (F0: 0.04 skin / plastic, coloured for metals), Fresnel and its colour the reflectance at grazing angles (F90). Real time and ray traced.

- Clicking the Sky shows its settings in Properties (the panel used to stay hidden). The HDRI's background options (Show as background, Background blur) moved into the Sky light settings, next to its file, strength and rotation, as in Marmoset.

- Glass / transmission: Reflectivity > Specular now sets how strongly glass reflects (1 = what its IOR gives, 2 = 4x), in real time and ray traced, as on a Marmoset cornea - before, glass reflected by its IOR only and Specular did nothing. The eye cornea and wet layer presets use 1.6 (wet and glossy) and no dispersion.

- Normals (As imported / Soft / Auto) for many meshes at once: on the character (all its meshes), on a group, and on every picked mesh - shading only, no subdivision.
- Pivot: Insert toggles pivot editing (as in Maya; holding D still works); Center pivot puts it in the middle of the mesh (Reset puts it back on the mesh's origin).
- UV Editor: Layout > Arrange: Pack / Along U (one row) / Along V (one column). Pin / Unpin / Unpin all / Invert pins (also on the right-click menu): Unfold and Optimize leave pinned UVs where they are; pins show blue. Optimize keeps borders (on: borders stay, off: they relax too).

- Graph Editor: with several rig controls picked (box select, Ctrl+A), every one's curves are listed and drawn, under a heading per control - not just the last one clicked.

- Leaner rigging UI. Rig builder: Character, Rig, guide buttons, Edit guides / Symmetry, Modules (with Bendy limbs inside), then Build / Remove side by side; guide extras fold under "Guide options", and skin / controls / templates settings under "Build options". The Controls and Animation sections are one "Animate" section (mocap and inbetweening folded); Quick auto-rig and Delete all rigs are gone (the Rig builder's Controls option and Remove cover them). A picked control shows its attributes first, its Look folded (shape transform folded inside). Outliner rows drop the grey type tags (the icon says it), keeping Viewing / Cloth / Reference.

- Rig builder: finger joints all share one bend axis (Z across the palm, pinky to index), like the Jigsaw / Maya hand - every knuckle curls about its own Z; the right hand mirrors the left. The thumb keeps its own plane. (Each joint used to take world up on its own, and A-pose fingers flipped axes joint by joint.)

- Rig controls hide behind the meshes in the ray traced view too (they were all drawn through the body there); poles, feet and picked controls still show through.
- Several controls picked (Maya's Channel Box): attributes change on all of them and are keyed on each - hand Fist / Cup / Spread / Relax / finger curls, IK / FK switch and blend, stretch and lengths, foot roll and the rest; look settings (shape, size, colour, opacity, thickness) too. Zero and Key act on every picked control.

- Rig builder: Modules is a bold section like the others; module boxes have a visible edge and modules that are off are greyed out.

- Rig builder, its own skeleton: "Rebind skin" (on) - Rebuild rig rebinds the skin itself (heat map, clothes copy the body) instead of a separate button; off keeps the file's skin and your painted weights.

- Ray tracing: fixed the floor's white specks / blotches. The floor (and meshes) left some surface fields unset, so now and then a floor point became a sparkly, stretched mirror with a near-infinite highlight; the denoiser spread those into big white blotches, more the longer it ran. Every surface now starts from zero, and no single sample can be absurdly bright.
- Rigging: Rebind character (heat map + clothes copy the body) - in Skin weights, and in the Rig builder for a file's own skeleton. Unbinds the character's meshes at the bind pose, binds the body with the heat map, then everything else copies the body.

- Render panel > Ray tracing: ray tracing on/off, bounces, viewport samples, resolution scale, the Denoiser (Off / GPU / CPU, quality, strength) and render samples - all in one place (moved from the Viewport panel).

- Viewport toolbar: the Ray traced menu has the Denoiser (Off / GPU / CPU).

- Outliner (Maya-style): no Character / Objects / Cameras / Lights headings - each character, prop, camera and light is its own row at the top with its type icon, its parts indented under it (Rig controls and Animations keep their heading). The skeleton opens into a real joint hierarchy: indented by parent, each joint folds, double-click frames it.

- Rig builder: with "Clothes copy the body", Keep painted weights gives only the body its painted weights back; the clothes then copy the body (their old weights used to come back over the copy).

- Skinning: heat map binding (Blender's automatic weights / bone heat) - each joint's weight spreads over the surface from the bone it's nearest, so it follows the shape and doesn't jump across gaps. On by default (Skin weights > Bind > Heat map); runs on all CPU cores.
- Skinning: the pelvis no longer takes the waist - the belly and lower back go to spine_01; the pelvis keeps the hips and seat.
- Skinning: Copy weights from the body (Maya: Copy Skin Weights, closest point on surface) - clothes, hair and eyes take the weights of the body under them. Rig builder > "Clothes copy the body" (on): the body (a mesh called Body, else the biggest) is bound first, then every other mesh copies it. Also a button in Skin weights > Bind for any unskinned mesh.
- Outliner: clicking Sky selects it and shows its light settings (None / Studio / HDRI, colours, strength, rotation, bounce, reflections) in Properties.

- Rig builder > Controls: Rig builder / Quick auto-rig. Quick auto-rig builds the joints and skin from your guides, then puts Quick auto-rig's controls on them (FK/IK spine on the COG, reverse feet), keeping the correctives and twist joints. Main character only.

- Rig builder / Quick auto-rig: elbow poles always go behind the arm (an A-pose arm hanging down steeply was taken for a leg and got its pole in front, like a knee).

- Hair shader: Melanin (like Maya's aiStandardHair) - Melanin Amount (white/blonde to black) and Melanin Redness (ginger/auburn); the Albedo colour only tints it. The Hair preset now starts as natural brown hair instead of white.
- Viewport: Shift+click adds a mesh to the selection (or takes it out), like Maya. Shift+drag still turns the key light.

- Mesh settings > Normals: As imported / Soft / Auto. Soft shades the mesh smooth without subdividing it (Maya's Soften Edge, Blender's Shade Smooth); Auto keeps edges sharper than an angle hard (auto smooth). Saved with the scene; subdivision uses the new normals.
- Character > "Part of" now applies to every picked mesh (Ctrl+click several), not just the last one clicked.

- Rename characters (main and added) and lights, including the Key / Fill / Rim studio lights, in the Outliner: double-click, F2, or right-click > Rename (characters). Names are saved with the scene.
- Roughness at or near 0 now gives the shiniest, smallest highlight instead of the highlight fading away (real-time and ray traced).

- Ray tracing: the floor's tile lines and checker fade out with distance, so far floor no longer aliases into horizontal stripes that the denoiser kept as white streaks.

- Faster scene opening with ray tracing on: compiled shaders are now cached (`%LOCALAPPDATA%\Stager\ShaderCache`), so only the first launch after an update compiles them, and the ray tracer compiles in the background instead of freezing the app (the viewport shows the real-time render with "Preparing the ray tracer..." until it is ready).
- Ray tracing: cleaner floors and backgrounds. Once light has bounced off something matte, shiny surfaces it meets are treated as a little rough and glass lets it straight through (path regularization, as Marmoset/Blender do), removing the specks and blotches from chance highlights and caustics (e.g. through an eye's cornea).
- **Ray tracing: bounced light is capped** (Blender's Clamp Indirect), so a studio sky's small bright panels, found now and then by a bounce off the floor, no longer wash the floor out white once averaged and denoised. The first denoise waits for 16 samples (then 64, 256...).
- **Eye wet layer (clear)** (was Eye / wet) is now the see-through tear film round the eye: thin, IOR 1.333, glossy. The old glossy, opaque look is **Eye sclera (glossy, opaque)**.
- **Denoiser for ray tracing** (Intel Open Image Denoise, the one Blender uses): *Denoiser* GPU (fast, on NVIDIA cards) or CPU (keeps the most detail), *Quality* and *Strength* (as in Marmoset), in the ray tracing settings. It runs at 16, 64, 256... samples and when the samples are done, without holding up the viewport, guided by each pixel's surface colour and normal; exported images are denoised too. Its DLLs ship next to Stager.exe (licence in licenses/OpenImageDenoise).
- **Ray-traced highlights the size of the light:** a light's highlight aims at the point of the light nearest the mirror direction and spreads over the light's size, so it's a crisp disc that grows with the light's **Size** / **Softness** (like Blender), and appears straight away instead of slowly out of grain.
- **Cleaner ray-traced noise:** each pixel's random numbers are properly mixed (neighbouring pixels lined up before, making blotchy, blocky noise).
- **Ctrl+D duplicates** the picked meshes in place (Maya), each in the same character / group, and picks the copies; also *Duplicate* on a mesh's right-click menu. Saved with the scene.
- **Drag meshes in the Scene panel** onto a character to put them in it, onto a group to put them in that group, or onto *Objects & set* to make them props (the picked meshes move together); also *Move to* on a mesh's right-click menu. Skinned meshes stay with their skeleton.
- **Real-time glass bends realistically:** it follows the refracted ray (IOR) down a **Depth behind** (Transmission; a cornea over the iris ~3 mm) and shows what's there, so the bend scales with the object and its distance instead of a fixed shift of the screen (which scrambled small or side-on objects); capped like Marmoset's distortion limit.
- **Ray tracing: no more specks around glass:** light from a bright sky focused through glass onto the floor (caustics) and glass highlights seen after a bounce are capped, so they average out instead of leaving white specks; rays that can't get out of glass reflect instead of turning into black specks.
- **Glass gets the lights' highlights** in ray tracing (a cornea's catch-lights); before, glass only reflected its surroundings.
- **Thin glass** (*Transmission > Thin (a shell)*): reflects like glass without bending the light - for a cornea, a bubble, a window - so the iris shows clearly instead of a milky blur. New **Eye cornea (clear)** preset uses it (IOR 1.376, glossy).
- **Real-time glass** no longer lights up like white plastic: it has no diffuse colour, what's behind shows through and its highlights sit on top at full strength.
- **Quick auto-rig:** the spine gets FK circles *and* IK (mid, chest), switched with the COG's IK / FK buttons (starts in FK, like the Maya rig); the right side mirrors the left's behaviour (the right clavicle's control faces the right way); IK legs get the reverse foot (foot / ball / toe / heel roll, bank, twists); IK arms and legs get FK controls to switch to; each finger's first control rides on the hand joint.
- **Bake clip to rig:** the fingers are keyed against the clip's hand (they landed off the hand), and the FK spine circles are baked too.
- **Spine mid pushed far no longer flips:** the chest hangs from the mid, so the mid's push isn't added to the chest's end of the curve a second time (it threw that end past the chest); and the curve can't fold back on itself whatever the controls do.
- **IK to FK lands on the IK foot / hand:** the knee / elbow only turns on its hinge, so the match now swings the thigh / upper arm until the FK ankle / wrist sits on the IK one, then matches the foot / hand (it could end up beside it).
- **Fist thumb:** the thumb bends across the palm toward the fingers (not like a finger), its base swings across and barely curls, and its last two joints do the curling - it lies over the fingers.
- **Keep painted weights fixed:** Rebuild rig gives each point its painting back by where the point is, not by its number in the mesh (a rebuilt mesh can hold its points in another order, which gave points other points' weights - torn clothes at the hips).
- **No biceps / triceps correctives** on new rigs (removed).
- **Mirror weights fixed:** a mirrored point now takes the twin joint from the rig's own skeleton (it could take the file's same-named, unmoving joint, so the skin stretched back to the rest pose - the spikes at the foot); points with nothing across from them stay as they were; and the result is cleaned up (slivers under 1% dropped, every point adds up to 1).
- **Skin weights folds into parts:** *Mirror weights*, *Bind*, *Attach to a joint (prop)*, *Paint weights* and *Correctives* open and close on their own. Mirror weights is always there (no mesh picked: every skinned mesh).
- **Spine IK / FK is a real switch:** the COG has **IK** and **FK** buttons; only the set in use shows (FK: a circle per spine joint, the top one too; IK: mid and chest), and switching matches the other set to the pose (keyed when the spine's animated or Auto key is on). The FK chain no longer carries the IK controls. Rebuild rig for it (Spine controls: *IK / FK switch*).
- **Front view / Side view** turn the camera square on without zooming out.
- **Relax** eases the thumb in too (mostly at its base and middle, a little at its last joint).
- **Spine IK no longer flips:** the spine follows its curve a small step at a time from the hips (Maya's spline IK with advanced twist), so moving the mid above the chest bends it round instead of flipping the joints above.
- **Spine stretch** on the COG (off: the spine keeps its length).
- **Right-hand finger controls** are now the true mirror of the left's (they were half-mirrored: the drawing flipped but not the frame).
- **The hand is the Jigsaw (Biped Rig Builder) hand:** `hand_l > index_meta_l > index_01_l > index_02_l > index_03_l` (no tip joints - the last joint owns the fingertip), thumb `thumb_meta_l > thumb_01_l > thumb_02_l`, and four wrist correctives (front, back, out, in). Each meta has a control that carries its finger; *Metacarpals* (on by default) can be turned off in the Hand module.
- **Rig templates:** *Save template* / *Load template* in the Rig builder keep the guides (scaled to the next character), modules, corrective ranges and painted skin weights (by joint name, nearest point), for building similar rigs fast.
- **Fit to mesh, once the guides are placed, centres them** inside the mesh across their bone (keeping where you put them along it), and no longer moves the camera. Shift-click places them all again from scratch.
- **Guide gizmo** follows the joint in Object mode: Y down the bone, Z to the front.
- **Custom control shapes with CVs:** right-click a control > *Edit CVs* (or *Custom (CVs)* / *Edit CVs* in its Look): click CVs (Shift adds) and move / turn / scale them with W / E / R; *Mirror CVs to the other side*. Esc finishes.
- **Scene panel:** headings start at the very left with everything one step in; picked rows are blue, so they no longer look like headings.
- **Wireframe (4)** shows every edge, through the mesh too, for placing things inside it.
- **The transform gizmo** keeps its arrows pointing the same way wherever the camera is.
- **Skinning:** a second, local blending pass where the thighs meet the pelvis; the pec and lat correctives follow the arm less.
- **Corrective ranges (min / max):** *Skin weights > Correctives* edits each _cor joint: **Starts at** / **Full at** (the bend range, with *Starts here* / *Full here* to take it from the pose), **Move** (out, up, forward at the full bend), **Bulge** (the skin around it swells or shrinks), **Follow** and **Push out**. Edits go to the other side's twin too. Picking a _cor joint in the joint list opens it.
- **Chest correctives:** new rigs get **chest_l/r_cor**, which keeps the nipple area on the ribcage while the arm lifts; the pec corrective sits by the armpit and goes further with the arm.
- **Rebuild rig keeps painted weights** (*Keep painted weights*, on): each mesh gets its painting back joint by joint name; new joints keep the share the fresh bind gives them.
- **Elbow / knee:** all three rotate rings are back so it's easy to grab, but only the hinge axis turns it.
- **Cup** now shapes the hand round a ball: every finger joint curves, the fingers fan a little and the thumb comes round to face them.
- **Head World space** works like a Maya orient space: the head stays on the neck and only its turn is held to the world (Chest / COG the same). Zeroed out, it's the built pose in any space.
- **Box select** picks every control any part of which is in the box, not only those whose pivot is.
- **Reset arrows** (like Unreal's Reset to Default) beside the control's look, hand and foot attributes, IK lengths, the correctives and the Transform fields, shown while a value isn't its default.
- **Scene panel search** (Ctrl+F): type part of a name to list matching meshes, joints, controls, lights and cameras.
- **IK / FK switching keeps the pose and stays:** switching an arm or leg snaps the other set onto the pose and keys it (when the controls are animated or Auto key is on), so the switch no longer lands on top of the old IK / FK keys. Switching to IK starts the reverse foot flat; a straight limb's pole stays on the side it was on.
- **Mirrored behaviour on the right side:** after a (re)build, the right side's FK controls (clavicle, arm, leg, fingers) and IK hand face as the mirror of the left's, so the same rotation on both sides moves both arms out (or in, or forward) together, like a Maya rig mirrored with Behavior. Finger curls work in the control's own space either way.
- **Leg poles:** follow their IK foot by default, with *Space* to switch to World or the COG; they no longer end up on top of each other when the knees bend a little inward.
- **Spine:** a **hips** control under the COG turns the pelvis alone (reverse spine); chest and mid are smaller circles; the spine curve only shows while a spine control is picked. The Spine module's *Spine controls* is **FK**, **IK** or **FK + IK** (FK controls up the spine that carry the IK mid and chest).
- **Foot:** **Ball roll** (the heel lifts, the toes stay flat - for runs), **Toe roll** (up on the tips) and **Heel roll**, keyable, beside Foot roll, Bank, the twists and Toe tap.
- **Rig look:** the global control is a plain yellow circle inside the green dashed master; the hand switch is a sphere out past the back of the hand; clavicle arrows sit further out from the neck; bendy mid controls are off unless the module asks for them.
- **Hiding controls:** *Rig controls* in the viewport's Show menu; **H** hides the picked controls, **Shift+H** shows everything again. With controls hidden, clicking the body picks the mesh.
- **Skin step lists every mesh** (body, clothes, hair, props): pick one to bind it or paint its weights, even after the rig is built. **Attach to that joint (prop)** binds a whole mesh rigidly to one joint (a weapon in the hand, a hat on the head).
- **Bind skin keeps left and right apart:** a point clearly on one side never takes weight from a joint clearly on the other (pants legs, inner thighs, hands at the hips).
- **Upper arm / thigh twist holds the shoulder and hip:** the first twist joint now holds the top still fully, the next lets half the roll through, the bone itself takes the elbow / knee end - and skin binds the same way (the slice at the shoulder on the first twist joint). Rolling the upper arm turns the elbow end and fades out toward the shoulder. (Rebuild / rebind.)
- **Mirror skin weights, clearly:** Skin weights has **Mirror weights - Left -> Right / Right -> Left** (the character's own left and right), for one mesh or *Every skinned mesh*. It mirrors at the bind pose across the hips, so a mesh modelled off the world's centre mirrors across the body.
- **A smaller Rigging Toolkit:** Rig builder, Skin weights, Controls and Animation up front; Add control, Constraints, Set Driven Key, Curves, Sockets, Quick auto-rig and Display folded under **More tools**. The duplicate control list is gone (the Scene panel has it), exports live in File > Export, the Modules list folds once the character is rigged, and Retarget / Bake moved to Animation.
- **Rename meshes in the Scene list:** double-click a mesh (or select it and press **F2**), type, Enter (Esc cancels).
- **Skin weights by the skeleton's hierarchy:** the paint influence list is the skeleton as a tree (fold arrows, left blue / right red / middle yellow); joints with weight on the mesh in full colour, the rest dim - pick a dim one to add it as an influence and paint onto it (Maya's Add Influence). **Bind to: Ticked joints** binds a mesh to just the joints ticked in the tree (ticking a joint ticks its branch).
- **Fix: the right hand's finger curls** (Fist, Cup, each finger) turned the wrong way on the mirrored right side.
- **Controls start with no Shape turn:** turning a control to the character's axes keeps its drawing in place by its offset and box size, not a turn.
- **Set Driven Key** (Rigging Toolkit > Set Driven Key), like Maya's: one channel drives others through key pairs - load the driver and the driven from the selection, pick the driver's channel and the driven channels, Key; move the driver, pose the driven, Key again. Linear between keys, held past the ends; any channel of a control, mesh, light or camera, and custom attributes (Fist, IK / FK...). Saved with the scene, by name (survives rebuilds). Channels that have animation keys can't be driven (they'd fight).
- **Export the rig to Maya** (File > Export > Maya rig (Python)): a script that rebuilds the rig on the same character in Maya - control curves (colours, shapes) in zeroed offset groups with the same hierarchy, FK constraints on the joints, each IK limb as an FK and an IK chain (RP solver, pole vector) blending the bind joints by an **ikFk** attribute (the unused set hides), the spine between hips and chest, your constraints and your set driven keys. Import the character first (the Character FBX export, or its own FBX).
- **Export the rig to Blender** (File > Export > Blender rig (Python)): the same rig as control bones (CTRL_...) in the imported armature, with custom shapes and colours, Child Of constraints for FK, IK with the pole and its angle worked out, an **ikFk** property driving the blend, the spine, your constraints and driven keys as drivers. Stager's space is fitted onto the armature from the joints, so the FBX import's axis / unit settings don't matter.
- **Constraints** (Rigging Toolkit > Constraints), like Maya's Constrain menu: make any joint, control or mesh follow one or more targets - joints, controls or meshes - as **Parent**, **Point**, **Orient**, **Scale**, **Aim** (an axis at the targets, another kept up) or **Pole vector** (an IK hand / foot's elbow or knee aims at a control). Several targets blend by weight (key the weights for space switching); *Maintain offset* keeps it where it is. Pick the driven and the targets from the selection, or pick controls in Maya's order (targets first, driven last). Each can be switched off, re-weighted or deleted; saved with the scene; they survive rebuilds (they remember names).
- **Export a rigged character** (File > Export > Character (FBX: meshes, skeleton, skin)): every visible mesh with its polygons (quads stay quads), normals, UVs and materials, the skeleton at its rest pose, the skin weights (a cluster per joint) and a bind pose - in cm, Y up - for Maya, Unreal (Skeletal Mesh), Blender and the rest. A mesh rigged and painted in Stager goes straight out.
- **Scene list reworked for clarity:** parents (a character, a group, the skeleton) have fold arrows; what's inside them is indented on a faint guide line in slightly greyer text; each row says what it is on the right (Character, Skinned, Mesh, Cloth, Joints, Prop, Set, Reference, Group, Studio / Sun / Spot / Point / Area, Viewing, From file). Categories run Character - Rig controls - Animations - Objects & set - Cameras - Lights - Clothing - Colliders - Snapshots. Added characters no longer show "###" in their name.
- **Camera lock lives in the Scene list:** the camera you're looking through has a lock on its row (Cameras is always listed, with the Perspective camera).
- **Annotate (like Epic Pen):** View > Annotate, or **Ctrl+Shift+D** - draw over the whole window with the mouse or a pen. 1-6 colours, wheel for size, right-click or Ctrl+Z takes a stroke back, C clears, Esc puts the pen down (the ink stays until View > Clear annotations).
- **Foot roll works like a Maya reverse foot:** 0-30 degrees rolls onto the ball - the heel lifts and the toes stay planted (the foot peel of a walk) - 30-60 hands over to the toe tip, past 60 up on the tip; negative rocks onto the heel. The toes now stay planted even with the toe control riding on the foot (it was turning them back up). Ball / Toe / Heel roll still add on top.
- **Picked controls turn in their own axes together:** with Object axes (the default), turning several controls gives each the same turn in its own axes - so both clavicles go up, both arms go out (World axes: the same world turn, as before).
- **Spline-IK spine like Maya's:** the chest rides on the mid control - turning the mid carries the chest and shoulders, the chest turns the upper body, and the curve bends between. (Rebuild.)
- **Pole vectors stay behind the mesh** (Draw: On top shows one through it).
- **Bendy arms and legs** has one box under Modules (and works on a file's own skeleton with its twist joints).
- **The head's box stays over the head** when the control is turned to the character's axes.
- **Skin bind:** left and right kept apart closer to the middle (crotch, inner thighs).
- **Viewmodel (FPS gun reel)** (New from preset): a grey room with the grid; the camera at eye height looking the way the front view looks (-Z, so a viewmodel made in Maya lines up), about 90 degrees across, the 16:9 frame shown, and the camera locked; white reference cubes in that frame (a 3x3 grid far ahead, bigger ones at the corners and edges) as a locked "Reference cubes" group; and a **rigged placeholder pistol** in the viewmodel spot - gun, slide and trigger controls - to swap for your own. The same camera and cubes can be added to any scene: lighting dropdown > *Viewmodel set*.
- **Lock camera:** no orbit, pan, zoom or framing until you unlock it (the lock on the camera's row in the Scene list); the view dropdown shows [locked].
- **Select all controls, no meshes:** **Ctrl+A** (or *Select all* in Controls) picks every control you can see. **Box select** picks controls first - drag a box over them; Ctrl adds to the pick. With *Click the body to pick it* off, a box in the Rig workspace never takes the skinned meshes.
- **Layers with Reference (like Maya's display layers):** a mesh group in the Scene list has an eye (hide / show all of it) and a lock - **Reference**: you see it, but clicks and boxes go through it. Group meshes with Ctrl+G.
- **Neck stretch:** the head control moves as well as turns; moving it spreads the stretch evenly down the neck joints.
- **Joint size** is in the viewport's Show menu (and goes down to 0.05x).
- **Lights hold still while you drag them:** the light's handle follows the drag instead of being rebuilt from its angles every frame (that fought the gizmo and made the light shake), and a sun swings around the same point its handle is placed from.
- **Hide the icons, keep the lights:** Show > *Icons (lights, cameras, colliders)*, or **I**, hides the viewport's light / camera icons and light direction lines; the lights keep lighting.
- **Pick meshes in the Rig workspace when you want to:** *Click the body to pick it* (Skin weights, or the Show menu) lets a click on the body select the mesh - to bind it or paint its weights per joint - while the controls are showing, like Maya's selection mask.
- **The floor's reach follows the camera:** pulled back, the floor reaches further before the haze takes it; closer in, it fades sooner - so the atmosphere spreads the way it would.
- **Master, global and COG** face the way the character faces (Y up, Z forward), flat on the ground.
- **Free rotate fills the rotate gizmo:** the middle area that turns on every axis now reaches most of the way to the rings (they still take a click on their outer part).
- **Elbows and knees are hinges:** their FK controls turn about the one axis the joint bends on - the rotate gizmo shows just that ring, the channels list just that rotation, and IK-to-FK matching keeps to it.
- **Offset groups (like Maya's zero groups):** a built rig's controls read 0 0 0 at the bind pose - the rest sits in an offset above each control - so Zero, keys, mirroring poses and the Graph Editor work from clean values. Saved with the scene; Unreal export includes it.
- **Spine, hips, chest, neck and head controls turn on the character's own axes** (Y up, Z the way it faces), with their circles lying flat.
- **Mirrored right side keeps its shapes pointing the right way** (the clavicle arrows point out over each shoulder again).
- **Twist joints from the file are driven:** a skeleton's own upperarm / lowerarm / thigh / calf twist joints now spread the twist - the shoulder and hip stay put and the roll fades in toward the elbow / knee; the forearm and shin take the hand's and foot's twist toward the wrist and ankle.
- **Feet on a file's skeleton:** when the names table finds no toe joint, the foot's own child is the ball - so Ball roll keeps the toes flat on the floor and the character's facing (for elbow poles, behind the arms) comes from its feet.
- **Clean soft shadows in real time:** wide, soft shadow edges come from a pre-blurred copy of the shadow map (exponential variance shadow maps, blurred to the penumbra's width) instead of a handful of scattered samples, so a big soft key light gives smooth shadows with no grain or blotches; the sharp part near contact still reads the full-detail shadow map. The shadow map is 4096 by default (Lighting > Shadow quality).
- **Fit to mesh finds the fingers:** the hand is cut across through its triangles; the separate outlines are the fingers. Each finger's guides go from its knuckle (behind the webbing) to its tip, centred in the finger, and the thumb's from its base by the wrist to its tip. The right hand mirrors the left. If the fingers touch (no gaps), they keep the template's places and a message says so.
- **Smooth preview is a preview (like Maya's 3):** the mesh shows smooth, and its wireframe is your own cage - the original edges, following the smooth surface - not the subdivided triangles. Modelling, binding and export still use the original mesh.
- **Meshes into a character:** a mesh's details have **Part of** - the main character, an added character, or *None (a prop or set piece)*. Ctrl+click several meshes in the Scene list and set it once for all of them (clothes, hair, eyes, armour): the Rig builder fits its guides to them and binds them with the body. Skinned meshes stay with their skeleton.
- **Fit to mesh reads the body:** the guides land on the crotch and each leg's centre, the shoulders (from the torso's edge and the top of the arm beside it), the neck's narrowest point and the top of the head, and the spine, neck and legs are spread between those - not just the template stretched to the character's height. The arms still run from the shoulder to the farthest fingertip (T- or A-pose).
- **Rigging Toolkit reads simply:** sections are named for what you're doing (Rig builder, Skin weights, Controls, Animation, Curves, Sockets, Quick auto-rig...) without step numbers, section names are in one case everywhere, and checkboxes and buttons line up on the left instead of starting halfway across the panel.
- **Start screen:** the figure stands on the same line as STAGER, from the top of the letters to their baseline.
- **Each finger curls on its own:** the hand switch control has *Each finger* - Thumb, Index, Middle, Ring and Pinky curl, keyable, on top of Fist.
- **Hands:** the palm side is found from how the fingers rest (then the thumb), so Fist / Cup / Relax curl toward the palm.
- **Rotate gizmo:** the middle of the rotate gizmo is free rotate (a faint disc shows it) and wins over the rings crossing it. Gizmos start on the object's own axes (the toolbar button switches to World).
- **Fix:** the Scene panel's "Missing PopFont()" message again (a panel inside could leave a font pushed).

- **Opening Stager:** a roomy Stage - the viewport, the Scene on the right (Materials, Lighting, Camera, Render as tabs behind it), the timeline below, the grid on and a sphere to look at.
- **Timeline length like Maya:** an empty scene's timeline runs 120 frames; type a playback end past the end and the timeline grows to it (saved with the scene). A clip still plays its own length until you change it.
- **Fix:** a "Missing PopFont()" message from the Scene panel.
- **Wiggle (secondary motion):** a cloth mesh's *Motion* can be **Wiggle** - it lags behind the body on a spring and catches up, like hair in games, instead of hanging and folding (no gravity, no crumpling, no collisions, so it's quick). *Stiffness*, *Damping*, *Droop*; painting / Pin top still sets what's held. Meshes named hair / ponytail / braid / bangs start as Wiggle.
- **Simulate workspace** (the workspace menu, top right): the Physics panel on the right, the timeline below to play the simulation.
- **Picking controls:** in the Rig workspace a click on the character's body no longer takes the selection from the controls (it just lets go of them - pick meshes in the Scene panel); controls are easier to hit.
- **Timeline strip** is just tall enough for its rows (no empty space under the ruler).
- **Rigging Toolkit flows down the process:** 1 Build the rig, 2 Skin (bind, paint weights), 3 Controls, 4 Animate (inbetweening, bake to rig), 5 Extras (curves), Sockets, Export (Unreal Control Rig). The older no-guides auto-rig is folded away at the bottom.
- **Animation plays through the rig:** a clip that's playing when the rig is built, or an animation imported onto a rigged character, is plotted onto the controls - tweak it, key over it, delete keys (Reduce keys cleans it up), like Maya / MotionBuilder.
- **Rig controls:** Shift / Ctrl + click picks several (viewport or Scene tree) - the gizmo moves or turns them together, S keys them all. **Edit shape** moves / turns / scales a control's drawing with the gizmo without touching its pivot, orientation or the joint (plus *Shape turn*). The COG is a flat box turned to the world; clavicles are arrows over the shoulders (outside the mesh); the head's box floats above it - from either builder.
- **Hand switch control** (beside each hand): the arm's **IK / FK** plus Fist, Cup, Spread, Relax. IK arms are on by default in the quick auto-rig.
- **Stretchy IK limbs:** *Stretchy* on an IK handle, and keyable *Upper / Lower length*.
- **Smooth preview level 2 keeps the level-1 wireframe** (like Marmoset): smooth shading, a light cage of lines.
- **Brush size:** hold **B** and move the mouse sideways (no click needed) while painting weights or textures; the brush stays put while it resizes.
- **Timeline:** **Auto key** is a clear record toggle (red when on, with a dot).
- **Look:** the Scene panel's text is a little smaller, its folds use the same arrows as the panels on the right, and its add / import icons are drawn (no longer clipped); the right column is narrower; the Rigging workspace opens on the Rigging Toolkit; the backdrop's surroundings are dark grey, not black; an uncoloured white material imports as soft light grey; the Cloth preset's sheen is a hint, not a glow.
- **Script Editor** (Window > Script Editor), like Maya's: run **Python** (the Python installed on this PC, 3.10+, or Python's embeddable package in a `python` folder next to Stager.exe) or **Stager commands** (`help` lists them: frame, get / set / key channels, list, select, open, undo, report). Python gets a `stager` module (cmd, get, set, key, frame, set_frame, controls, joints, meshes, lights, select, log); print() and errors show in the Output. Ctrl+Enter runs. The script is kept between sessions.
- **History** (Script Editor > History): everything that happened this session - each button, menu item, checkbox and value changed (with its panel), files opened, messages, warnings, script runs, undo / redo, crashes - written as it happens to `%LOCALAPPDATA%\Stager\logs` (the last 20 sessions). *Copy all*, *Copy warnings*, *Save bug report* (version, GPU, Windows, the scene, its warnings and the whole session) and *Logs folder*. Messages and the Warnings list have Copy buttons too.
- **Lights pick together:** Ctrl / Shift + click the key, fill, rim and your own lights in the Outliner. The Details then set what they share at once - On, Follow the model, Brightness (scaled together) and Colour - and the gizmo moves them together.
- **Lights stay put unless they follow:** *Follow the model* (off by default) now moves and turns a light with the character; the sun handles no longer drift around the stage when the character moves.
- **Fixes:** the timeline's current-frame marker spread across the whole bar in a still scene (it's at most a frame wide now, kept inside the ruler); the timeline's gear sits centred; one *Outlines* switch shows them in every renderer (no separate "In every renderer" box); **Vignette** darkens the whole frame like a lens, not just the background.
- **Unreal Control Rig export** (File > Export > Unreal Control Rig): saves a Python script that rebuilds the rig in Unreal 5 (Tools > Execute Python Script, with the skeletal mesh selected). Same control names, hierarchy, colours and shapes (from Unreal's shape library; poles as solid spheres), FK controls driving their bones, Basic IK limbs with their poles, and a 0..1 IK/FK switch under each IK handle. The IK spine comes over as FK spine controls. Stager's space is matched to the skeleton's by fitting the joints onto the bones, so axis and unit differences sort themselves out.
- **Inbetweening** (Rigging Toolkit > Inbetweening), after Cascadeur's: fills the frames between your key poses with motion - easing into poses while keeping the speed the poses around them set, overlap down the chains, rotations on arcs, planted IK feet that don't move, and styles for **Steps** (feet lift and land inside the interval) and **Jump** (the hips fly a ballistic arc for the time in the air). The frames are marked as generated: run it again after changing a pose, or Clear to get back to your poses. Not a trained AI model - the animator's rules, applied per control.
- **Curves** (Rigging Toolkit > Curves), like Maya's EP curves:
  - **Draw curve:** click in the viewport to add points - on the mesh under the mouse, else level with the last point. Enter or right-click finishes. Smooth curves pass through their points; *Closed* joins the ends.
  - **Edit:** click a curve to select it, click a point and move it with the gizmo; Insert point, Delete point (or Delete), Mirror copy (across the centre). A curve rides on the world, a control or a joint.
  - **Controls for points:** a small control on each point (Maya: a cluster per CV) - move them to reshape the curve, key them, parent them.
  - **Use it as:** *Shape of the selected control* (draw any shape you like - it's picked and coloured as the control), *Motion path for the selected control* (keyable Path position, Follow turns it down the curve), *Spline IK* on any joint chain (stretching to the curve or not), and *Joints near it ride on it* (point on curve / a ribbon: lips and brows follow the curve's controls).
- **Rig controls, like a Maya rig's:**
  - **Master and global:** a master control (big dashed green circle) now sits above global; both lie flat on the ground.
  - **IK / FK hides the set not in use:** in IK the FK controls hide; in FK the IK handle and pole hide (both show while blending). Switching keeps the pose and moves the selection to the matching control.
  - **Controls are solid:** they hide behind the meshes like any object. Pole vectors, bend controls, the IK feet (and face controls) still draw on top; each control can be set to *Behind meshes* or *On top*.
  - **Look:** thinner lines, box controls for the hips, chest and head (the head's floats above it), diamond poles and IK feet, target pivots on the balls of the feet. *Shape scale* and *Shape offset* per control.
  - **Controls face down their bone:** a control picks the child that carries the bone on (the neck from the chest, the middle finger from the wrist), so the chest and wrist controls no longer face the wrong way.
  - **Undo works on control moves** (an IK/FK follow that changed the rig every frame flooded the undo history).
  - **Hand settings control** on each hand (a cross above the back of the hand): **Fist, Cup, Spread, Relax**, keyable. FK finger controls follow the curl. *Curl the other way* if a hand curls backwards.
  - **Reverse foot:** the IK foot gets **Bank, Heel twist, Toe twist and Toe tap** beside Foot roll, keyable.
  - **Spline IK spine:** the spine follows a smooth curve whose ends leave along the hips and chest, bent by the mid control. The joints sit along it by length and turn with it; the curve shows faintly in the viewport.
  - **Corrective joints (_cor), the Biped Rig Builder way:** pivots at the hips, knees, elbows, wrists, delts and traps take half the bend (Maya's 0.5 / 0.5 pivot), and pec / lat / chest correctives sit between the chest and the arm (0.8 / 0.2). A new skeleton gets the set (Rig Builder > *Corrective joints*); a file skeleton's own _cor joints (Jigsaw's knee_front_l_cor, delt_up_r_cor, pec_l_cor ...) are driven the same way.
- **Better skin binding:** each joint owns its bone (twist joints split theirs into slices), weights fall off sharply by distance, are smoothed over the surface (welded across UV seams) so they don't jump to a nearby limb, correctives take a share around them, then at most 4 influences, tiny weights pruned, normalized. *Smoothing* sets how many passes.
- **Splash banner:** the art's subject on the left third, the name and logo at the bottom right.
- **Materials work like Marmoset Toolbag's:** the editor is a stack of modules - Texture, Displacement, Surface, Albedo, Microsurface, Reflectivity, Diffusion, Transmission, Reflection, Clearcoat, Occlusion, Emission, Transparency, Extra - and each bar has a picker on the right for its mode:
  - Texture: **UV / UDIM / Triplanar**. Displacement: **None / Height / Vector / Parallax**. Surface: Normals / Detail Normals. Microsurface: Roughness / Gloss. Reflectivity: Metalness / Reflective Index. Diffusion: Lambertian / Microfiber / Unlit. Transmission: None / Subsurface Scattering / Thin Surface / Refraction. Reflection: GGX / **Anisotropic / Glint** / Hair / Stylized Hair. Clearcoat: None / GGX / Thin Film. Emission: None / Emissive / Heat / **Fluorescent**. Transparency: None / Cutout / Dither / Fade.
  - **Maps:** each has a thumbnail (hover for a bigger preview), an on / off box that keeps the map but stops using it, load / remove icons and - for single-value maps - a channel picker (R G B A) and Invert.
  - **Texture tiling:** tiling (U / V, linked or apart), offset and rotation for every map of the material, in real time and ray traced.
  - **Screen:** maps laid on the screen instead of the UVs (halftone dots, hatching, comic print), following the model or fixed to the frame.
  - **Triplanar:** maps projected from three sides, no UVs needed - in object space (sticks to a skinned, moving model) or world space, with scale and blend sharpness. Normal and detail maps project too.
  - **UDIM:** load any tile (name.1001.png) and the whole set loads with it; tiles are now resolved in the shaders, so a set picked in the material editor shows straight away (it used to need a reload in the real-time view).
  - **Height / Vector displacement:** real geometry. The mesh is subdivided (1-16 per edge, Phong-smoothed if you like) and moved by a height map (scale in cm, mid level) or a vector map (tangent or object space). Silhouettes, shadows, skinning and ray tracing all see it. 16-bit height maps are read at full precision; UV seams are welded and borders with other materials stay closed. *Recalculate Normals* shades with the displaced shape.
  - **Anisotropic:** Burley's anisotropic GGX with anisotropy, direction and a direction map (brushed metal, hair-like sheen on cloth), real time and ray traced.
  - **Glint:** sparkling facets (car paint, snow, glitter) with intensity, density, scale and roughness.
  - **Fluorescent:** an emission colour that glows with the light falling on it.
  - **Detail normals:** a tiling normal map blended on top of the normal map (reoriented normal mapping), with its own tiling, weight, flip and a mask map.
  - **Parallax:** Displacement > Parallax with a height map, Depth, Depth Center, Contrast, Contrast Center, Offset and Quality, like Toolbag's. Parallax occlusion mapping works on any UVs (mirrored or tiled).
  - **Normal map convention:** OpenGL (Y+) / DirectX (Y-) / custom flips. Stager reads which one a map is when it's loaded - from its name if it says, otherwise from the map itself - and Detect reads it again.
  - **Microsurface: Roughness or Gloss** (a gloss map is read inverted).
  - **Reflection** picks the model - GGX, Hair or Stylized hair - and the hair settings sit right under it. Thin film, Sheen and Clearcoat are modules of their own.
- **Lights that move:** Stage > Lighting & sky starts with *Lights move with: Nothing / Camera / Model*, says when single lights turn with the model (with *Keep them still*), and the viewport shows a button while any light moves - click it to keep every light still. Each light's switch is now called *Turns with the model*.
- **A cleaner layout, like Marmoset Toolbag:**
  - **Workspaces** in a dropdown at the right end of the menu bar: Stage, Model, Texture, Rig, Animate. Rendering, Lighting and Physics are no longer separate workspaces.
  - **Splash screen** at start-up, like Blender's: a banner (put your own art in `splash.png` next to Stager.exe), New (empty stage or a preset), Open Recent, Open and Import. Click outside or press Esc to close; Help > Splash screen brings it back.
  - **The Scene panel** (was the Outliner) has the tree on top and the selected item's **Properties** below. **Lighting and Render** are tabs beside Materials on the right; viewport settings open from the gear on the viewport.
  - **World / Object** gizmo axes is an icon on the toolbar (a globe or a cube).
  - **Camera tab** (beside Lighting and Render), grouped like Marmoset: Lens (perspective / orthographic, focal length or field of view, 24-135 mm presets), Depth of field (focus on the model or a distance, a pick tool that focuses where you click, aperture), Exposure (tone mapping), Lens effects (bloom, flare, chromatic aberration, vignette, grain), Safe frame.
  - **Themes:** View > Theme - Studio Grey, Charcoal, Midnight, Warm Graphite.
  - **Wireframe through meshes** (viewport Show menu): hidden lines show fainter.
  - Materials are **double-sided** by default; the studio lights are gentler and the backdrop is matte.
  - **Timeline:** one row - playback, frame, the time bar, the clip and a gear for frame rate, speed, loop, turntable and importing animation. Keys, tangents and the playback range show in Animate and Rig. It only appears in Stage once the scene is animated. The Graph Editor and Sequencer use icons.
  - **Menus:** each command once. File has New from preset, Import and Export submenus; the Add menu is now **Scene** (add items and the Stage settings); View > Panels and the workspace dropdown are gone; the shortcut list moved to **Help > Keyboard shortcuts (F1)**.
  - **Toolbar:** select / move / rotate / scale, World / Object, pivot, snaps and the two render buttons. Import, add, display toggles and undo / redo live in the menus, the Scene panel and the viewport's header.
  - Fewer instruction lines in the panels; explanations stay in the hover tips.
- **New stage is empty** - no lights, backdrop or spheres (the first model you import gets the studio lights). Stager also starts on an empty stage, with Import / Open / Presets in the middle of the viewport. **File > New from preset:** Character showcase (the sample character), Animation (the same, in the Animate workspace), Still life (material spheres) and Cloth test.
- **Rig any character, several at once:** the Rig Builder has a *Character* picker (selecting a character or one of its meshes picks it too). Each character keeps its own guides and its own rig; building or rebuilding one leaves the others' rigs and keys alone. It used to refuse as soon as a second character was on the stage.
- **Remove rig / Remove guides:** *Remove rig* takes a character's controls, built joints and their keys off. Its own skeleton and skin from its file come back, or it's a plain mesh again if it had none. *Remove guides* takes the circles off without touching the mesh.
- **Retarget mocap onto the rig:** *Rig Builder > Animation > Retarget mocap onto this rig* matches an FBX (Mixamo, Unreal, HumanIK...) onto the built skeleton by joint names and bakes it onto the controls, a key per frame. *Bake the playing clip onto this rig* does the same for a clip already imported.
- **Rig a character's own skeleton:** the Rig Builder's *Rig* picker - *Its own skeleton* puts controls on the joints and skin from the file (Mixamo, Unreal, HumanIK names: the sample character works), no guides needed. *New skeleton from guides* builds joints as before.
- **IK / FK:** arms start in IK. The limb's *Mode* (FK | IK) is in the control's Properties, and grabbing the other set's control in the viewport switches too - the unused set always sits on the limb, so nothing jumps. Fixed: IK arm handles did nothing (the arms started in FK with no visible switch).
- **Pole vectors** point the right way: knees in front, elbows behind, worked out from the way the character faces when a limb is straight.
- **Rig controls in the Scene panel:** a tree of the controls with eye toggles; the selected control's Properties have its look (shape, facing, size, colour, opacity, thickness, visible, *Same look on its side*) and attributes (IK / FK, foot roll, space, rotate order, constraint). Controls are drawn without the black outline.
  - Fixed: importing an animation onto a skeleton built in Stager read past the file's joints (wrong poses or a crash), and the old skeleton set aside by the build competed with the new joints for the motion.
- **Delete any character:** the main character (the template's sample, a new stage's ball) can be deleted like any other: Outliner right-click > *Delete character*, *Remove from the scene* in its details, or Del. Its rig and skeleton go with it; Undo brings it back.
- **Guides stay centred:** the fit finds the character's centre line from its hips, belly and head (snapped to X = 0 when it stands there), using only that character's meshes. With *Symmetry* on, the spine, neck, head and face-centre guides stay on the line (shown dashed) and only move up / down and forward / back. *Snap centre to world X = 0* puts it exactly on the origin.
- **F frames the selected character** in the middle of the view; it used to frame everything on the stage, which left the character off to one side.
- **Gizmo:**
  - A *World / Object* button on the toolbar switches the move and rotate axes (rig controls too: they always rotated on their own axes before).
  - Rotate: drag inside the rings to turn freely (trackball), like Maya. The outer ring still turns around the view.
- **Rotate orders** for rig controls (xyz, yzx, zxy, xzy, yxz, zyx) under *Selected control*. Changing it converts the control's keys, so the motion stays the same.
- **Bind skin** binds a mesh to its own character's skeleton (an added character's mesh used to bind to the main one).

## 1.0 - 2026-11-28
First public release.
- **Installer:** StagerSetup.exe installs to Program Files with a Start menu entry, an optional desktop shortcut, .stage / .stager file associations and an uninstaller.
- **Where files go:** an installed copy keeps settings and layouts in %LOCALAPPDATA%\Stager, and renders go to Documents\Stager\Renders by default. A copy with `Stager.portable` beside the exe keeps everything in its own folder.
- **Code:**
  - The app is split into modules (`src/app`, `src/ui`, `src/io`, `src/render`, `src/scene`).
  - Icons, the logo and the web viewer template are embedded as Windows resources built from `assets/`.
  - Dead code removed and the build is clean with -Wall.

## 0.29 - 2026-11-28
- **Clay** now defaults to the warm grey-brown #6C624F, with roughness 0.45.
- **Camera cuts in the Sequencer:** a *Cameras* lane under the clips shows each shot as a block named after its camera.
  - Right-click the lane to cut to any camera at that frame, or make a new camera from the view and cut to it there.
  - Drag a cut to move it, or right-click it to change its camera, go to it or delete it (Del also deletes it).
- **The Timeline can't be squashed anymore:** its rows stay whole whatever resizes it (the window, the viewport, the Sequencer or the Graph Editor). It used to happen when something other than its splitter changed size.
- **Renders:**
  - *Ask where to save* always starts in bin\renders, unless you've typed a Folder.
  - **Overwrite now replaces the file.** A still is saved as exactly the name you pick; it used to get _0000 added, so it made a new file every time.
- **Modeling / Texturing have one bar:** the shelf takes the place of the top toolbar. It now has the snaps, pivot, wireframe, smooth preview, grid, ray traced and undo / redo too.
- **Iridescence is much more colourful.** The film's colour is now worked out over 16 wavelengths of light (purples, greens, golds), instead of 3 that blended to white bands. The base colour also dims a little under the film so the colours read. Same in ray traced.
- **The UV checker shows in ray traced mode too.**
- **Workspaces are listed in pipeline order:** Showcase, Modeling, Texturing, Rigging, Animation, Physics, Lighting, Rendering.

## 0.28 - 2026-11-25
- **Modeling is more visual:**
  - **A shelf** (Maya-style) under the toolbar in the Modeling and Texturing workspaces, with tabs: *Poly* (modes, move / rotate / scale, soft select, extrude, bridge, edge loop, merge, fill, delete, flip, relax, Quad Draw, grow / shrink, frame), *Create* (cube, sphere, cylinder, cone, torus, plane), *UV* and *Paint*. It also has the UV checker menu.
  - **The Modeling Toolkit** is now boxes of shaded icons with their names (like Blender's), not rows of text buttons. The tool options sit in a fold-out.
- **Moving vertices / edges / faces works:**
  - Press on a component and drag. It moves in the view's plane, with soft select, and you can undo it.
  - The mode switch now follows the mesh you have selected (it used to stick to an older one).
- **UVs were upside down:** the UV editor, the projections and painting now all agree with the texture. Painting on the mesh lands under the brush, and the thin triangle lines in the paint are gone.
- **UV Editor rebuilt like Maya's:**
  - **Select or Paint mode:** painting no longer pulls UVs around. *P* switches between them, and painting in the viewport switches it to Paint.
  - **Selection:** UV, Edge, Face and UV shell. Shift adds, Ctrl removes, and you can box select.
  - **Moving UVs:** move / rotate / scale (W / E / R). X snaps to the 0.1 grid.
  - **UV Toolkit** on the right, as icon boxes:
    - *Create:* planar X / Y / Z, cylinder, sphere, automatic
    - *Cut and Sew:* cut along edges, move and sew, select shells
    - *Unfold / Optimize*
    - *Align and Rotate:* ±90, flip, align min / max / average U or V
    - *Arrange and Layout* with settings: shell and tile padding, rotate shells, equal texel density, which tile
    - *Texel Density:* get / set px per metre for a map size
  - **Right-click menu** with the same tools.
  - **Display:** shell borders drawn thicker, flipped faces tinted red, a 0.1 grid, a UDIM tile grid (1001-1030), dim texture, U / V readout.
- **UDIM textures:** name.1001.png, name_1001.png or <UDIM> sets load as one texture. Tiles show and paint in the UV Editor.
- **UV checker on the meshes:** your colour UV grid (A1-H8, in bin\samples\uv_grid.png) or a black-and-white checker with U / V arrows. Find it in the shelf, the UV Editor or Display.
- **Paint brushes:**
  - Paint, Erase (back to the texture as it was), Blur.
  - **Projection:** load an image. It sits over the view and the brush paints its colours onto the surface facing you. Set its opacity, size and position in the brush panel.
- **Texturing workspace:** just the outliner, the viewport and the UV Editor (it has its own toolkit). The outliner's scrollbar is thinner.
- **Keys: copy and paste.**
  - In the Graph Editor, Ctrl+C / Ctrl+X / Ctrl+V the selected keys. They paste at the current frame, onto the selected object's same attributes.
  - Anywhere else, Ctrl+C / Ctrl+V copies the selection's keys on this frame, to paste a pose on another frame or another object.
- **Rig Builder:**
  - **Guides** can be selected and moved with the move gizmo (W), as well as dragged. Mirroring and Shift (with children) still work.
  - **IK fingers** (Hand module): an IK handle at each finger's last knuckle, with a pole. It rides on the hand and blends IK / FK like the arms.
  - **Sockets** (like Unreal), in Rigging > Sockets:
    - Named attach points on joints, as diamonds with axes. Click one to move (W) or turn (E) it; props in it follow.
    - *Add game sockets* makes weapon_r / weapon_l / back_weapon / hip_r / head_attach.
    - A prop goes in from Details > Follow a joint > Socket, or *Put the selected prop in it*. Keyed like any attach, so a sword can go from back to hand mid-shot.

## 0.27 - 2026-11-25
- **Rig Builder** (Rigging window, top), a first full pass like AccuRIG / Auto-Rig Pro:
  - **Modules:** Spine, Neck / head, Arm L/R, Hand L/R, Leg L/R, Face, plus any number of **Chains** (tail, hair, cape, ears) hanging from any guide. Each can be turned on or off with its own options:
    - spine joints, IK spine
    - neck joints
    - twist joints, bendy, IK/FK
    - which fingers
  - **Guides:** *Start guides* fits circles to the character from its height, arm line (T- or A-pose) and shape. Body guides are centred in the limbs; face guides sit just inside the skin.
    - Drag them in the front / side views. They're mirrored left and right; Shift-drag moves a guide and everything under it. Blue = left, red = right, yellow = centre.
  - **Build:**
    - **Joints:** Unreal-style names (root, pelvis, spine_0x, neck_0x, head, clavicle / upperarm / lowerarm / hand, fingers, thigh / calf / foot / ball, twist joints, jaw, eyes, lids, brows, lips, cheeks, nose).
    - **Skin:** bound by distance.
    - **Body controls:** global (carries the root), COG, IK spine (hips / mid / chest) or FK spine, neck, head (space switch), arms and legs with **FK and IK together** (IK/FK blend, snap IK<->FK, pole, space switch), **twist joints** that take the hand's / foot's twist, **bendy** mid controls, **foot roll**, fingers.
    - **Face controls:** jaw, **eye aim** (a master target and one per eye), **eyelids** (move down to close), **brow and lip ribbons** (joints along a curve follow the controls around them, like point-on-curve), cheeks, nose.
  - **Rebuild:** a skinned character is set aside (its old skeleton is ignored by bind / export / physics) and its meshes are re-bound, so you can rebuild from the guides any time.
  - **Saving:** the builder's joints, guides and modules are saved with the stage.
- **Selected control panel:** IK / FK slider (keyable), Snap IK to FK / FK to IK, Space (keeps the pose), Foot roll (keyable).
- **Controls are thicker, with a dark edge,** in stronger red / blue / yellow. There's a *Control thickness* slider.
- **Export animation** leaves out a skeleton the builder set aside.

## 0.26 - 2026-11-25
- **Shot cameras:** each saved camera is a real camera with its own keys.
  - Look through one (Outliner or the Persp menu); moving the view then moves that camera, and S keys it.
  - The perspective camera keeps its own keys, so switching cameras while a keyed camera plays works now (it used to snap back).
- **Camera cuts** (like Unreal's Camera Cuts track), a *Camera cuts* button on the timeline bar:
  - "Cut to <camera> at frame N", or "New camera from this view + cut here".
  - A list with frame / camera / Go / delete, and cyan markers with the camera's name on the timeline.
  - Playing and scrubbing switch cameras at each cut. Picking a camera by hand turns cuts off; the checkbox turns them back on.
  - The file's own cameras can be cut to as well.
- **Scene setup** (File > Scene setup, opens by itself for a Maya / Blender scene FBX):
  - **Type for each object:** Character, Prop, Set / environment, Cloth or VFX, guessed from names and sizes (fx_trail, floor, cape...).
    - Sets and VFX are left out of framing.
    - VFX glow in their colour with no shadow or ink line.
    - Cloth starts a simulation.
  - **Per object:** a material picker and a show toggle.
  - **Lights from the file:** *Use them* brings in the file's lights, placed and aimed, with brightness relative to the file. Up to 8.
  - **Cameras from the file:** look through them.
  - **Right-click > Type** on any mesh.
- **Material presets drag onto objects:** drag a preset (Scene setup) onto an object in the viewport and it gets its own new material with that preset, keeping its textures. Shift: the whole object. Material balls already drag the same way.

## 0.25 - 2026-11-24
- **Save changes? prompt:** closing Stager, New stage, Open (and opening a recent or dropped stage) ask Save / Don't save / Cancel when there are unsaved changes, including modeling and texture paint.
- **Graph Editor, Maya controls:**
  - **Middle-drag** moves the selected keys, from anywhere in the graph (Shift: one axis).
  - **Alt + middle-drag** pans, and middle-drag pans when nothing is selected.
  - **Alt + right-drag** zooms (Shift: one axis).
- **Edit imported animation (bake clip to rig):** Rigging > *Edit the animation*, like Unreal's Bake to Control Rig.
  - It puts the clip onto the rig's controls as keys (building a rig first if there isn't one), so you can clean up mocap or tweak an animation in the Graph Editor.
  - **Reduce keys** removes the keys the curves don't need, within a rotation / move tolerance, so the curves are editable instead of a key on every frame.
- **Export animation (FBX) bakes what you see:** the clip plus your keys, rig edits, ragdoll and hair / spring joints, a key on every frame, without the character's placement on the stage. Ready to import onto the skeleton in Unreal.

## 0.24 - 2026-11-24
- **Mesh colliders for cloth and hair:** tick any mesh in Physics > Colliders > *Mesh colliders* (or right-click it > *Cloth collider*), such as the head, a visor or a hood. Cloth and hair then collide with its real surface instead of capsules.
  - **Animated meshes** collide in their current pose.
  - **Speed:** only the part near the cloth is used, simplified to ~2.5 cm, so it stays usable.
  - **Each point stays on the side it starts on**, so hair under a visor stays under it.
  - **Cost:** about 15-25 ms a frame for a dense hair mesh on the head while simulating. Bake to play it back for free.
- **Cloth friction:** cloth now grips what it touches (capsules, meshes, the floor) instead of skating off.
- **Camera shake:** a *Camera shake* button on the timeline bar.
  - **Ways to key it:** *Impact here* (a jolt that dies away over the hit length), *Start handheld here*, *Ramp up to here*, *Stop here*, *Remove all shake*.
  - **Feel:** Amount, Speed, Roughness, Roll and Position jolt.
  - It's a keyable **Shake** channel on the camera, so you can shape it in the Graph Editor. It's the same on every playback and in renders.

## 0.23 - 2026-11-24
- **Marking menu (Maya):** hold the right mouse button over a mesh. Vertex (W), Edge (N), Face (E) and Object Mode (NE) sit around the mouse, with UV Editor, Frame, Texture Paint and Quad Draw on the diagonals and a list of tools underneath. Move onto an item (or flick toward it) and let go. A quick right-click still opens the full menu.
  - **Dolly is now Alt + right-drag** only, like Maya (plain right-drag used to dolly).
- **F frames the selection**, like Maya: selected vertices / edges / faces, the selected mesh (a shoe, the visor...), a rig control or a light. **A** frames everything.
- **The studio backdrop can be selected and edited** (it was locked): move or scale it with the gizmo, or edit its vertices.
- **Background colours:** Dark has a darker top, Off-white a mid-grey top, Navy (reel) a lighter navy bottom and floor, and the Studio room is darker.
- **Renders:**
  - **Ask where to save** (on by default): Render opens a Save As window, starting in the Folder. *Browse...* picks the folder.
  - **MP4 bitrate:** Standard / High / Maximum (about 25 / 50 / 100 Mbit/s at 1080p30). Windows' encoder used to drop to ~2.5 Mbit/s, which made gradients blocky. A faint fixed dither also stops banding in smooth backgrounds.
  - **Repeat (loops):** the video plays the range several times in a row (a walk cycle x 4). It's rendered once and repeated, so extra loops cost almost no time. It shows the length and estimated file size, with a warning when the video gets long or big.
- **Timeline can't be squashed:** its splitter stops before the Graph Editor (or anything else) covers its buttons.
- **Ragdoll no longer flies off:** bones that already touch in the start pose don't collide with each other (like Unreal), joints land on the floor instead of bouncing, limits turn bones without pushing the body, and speed is capped.
- **Bounce light (real-time):** your lights hit the floor (or the backdrop) and light the model from below in the floor's colour, darker inside the model's own shadow on the floor. It follows the lights. Lighting > Sky light > *Bounce light* (0 to 200%).
- **Softer, smoother shadow edges:** soft shadows always use 32 filter taps (they were grainy).

## 0.22 - 2026-11-23
- **Studio background is now a real photo-studio set:** a seamless paper backdrop (cyclorama) mesh that sweeps from the floor up into a wall behind the character, in a dark room, plus a chrome **mirror ball** beside them.
  - **Shadows:** the backdrop catches the character's real shadows, on the floor and up the curve. It doesn't block lights itself, so rim lights behind the character still reach them.
  - **What it counts for:** it's left out of framing, bounds and the shadow fit, it's locked (clicking it is like clicking the background), and it has no ink line.
  - **Settings** (Lighting > Background & floor): *Backdrop colour*, *Backdrop roughness*, *Mirror ball* on / off, *Fit backdrop to character*, and *Room top* / *Room bottom* to tint the room. It sizes itself to the character (bigger than 1.8 m = bigger set).
  - **Switching away hides it, and switching back shows it again.** It's an ordinary prop in the Outliner, so you can give it any material.
- **Dark** is the old Studio gradient (renamed from "Dark studio"). **B** now cycles Studio, Dark, Off-white, Navy.
- **Add > Shape:** *Mirror ball*, *Grey ball* (matte lookdev ball) and *Studio backdrop*.
- **First run and New stage** start on Studio; New stage keeps the background you were using.

## 0.21.1 - 2026-11-23
- **Fewer body capsules:** fingers no longer get their own; their skin counts toward the hand. Correctives and helpers (corrective, cor, twist, roll, driver, pose...) don't get their own either; they go to their main bone.
- **Bodies list** (Physics > Bodies): every capsule on its bones as a tree, like Unreal's Skeleton Tree, with its radius and an on / off tick. Click one to select it in edit mode.
- **Physics presets:** Default, Light & floaty, Heavy, Windy, Ragdoll: limp, Ragdoll: stiff.
- **Simulate (live)** (Physics > Ragdoll), like Unreal's Simulate: the character drops as a ragdoll right now, in real time. **Ctrl + drag** a body part in the viewport to pull it around. *Stop simulating* puts it back.
- **Cameras show in the viewport:** every FBX camera and saved view you aren't looking through draws as a small camera frustum with its name and an "up" marker. The selected saved view is highlighted.

## 0.21 - 2026-11-23
- **Colliders look like Unreal's Physics Asset editor:** soft, see-through filled capsules (a body plus a brighter core) instead of a tangle of lines.
  - **Colours:** body capsules are blue, your colliders orange, the selected one yellow, and switched-off ones grey.
  - Nearer capsules draw over farther ones. Your own colliders always show (softly); the body ones show with *Show colliders* or in edit mode.
- **Collider edit mode** (Physics > Collider edit mode > *Edit colliders*): click a capsule to select it, and hover to see which joints it spans.
  - **Body capsules** get their own settings: *Collides* on / off, *Radius* (x the automatic fit), and *Start* / *End* to push each end out or pull it in along the bone, plus *Reset*. Edits survive rebuilds and are saved with the scene.
  - **Your colliders** get the move / turn / scale gizmo.
- **Ragdoll** (Physics > Ragdoll): from a chosen frame on, the character goes limp and falls, Unreal-style.
  - **How it moves:** bones keep their lengths. Each joint has an **angular limit** (a cone, with sensible defaults per joint: spine 25 deg, knee / elbow 70, shoulder 85...) that you can edit one by one or scale all at once.
  - **Self collision** keeps body parts from passing through each other. It lands on the floor and your colliders, starts with the speed the animation had, and has damping.
  - Earlier frames play the animation. From the start frame it simulates frame by frame and caches, so scrubbing back and forth is instant. Hair, cloth and fingers follow the ragdoll.

## 0.20.1 - 2026-11-23
- **Key bar on top of the Timeline** (like Maya): **Key**, **Auto key**, then **tangent icons** (Auto, Spline, Linear, Flat, Stepped, each drawn as its curve) and the **Graph Editor** button. They used to sit at the end of the second row, where they fell off the edge.
  - **Tangent icons:** apply to the keys selected in the Graph Editor, or else to the selection's keys on the current frame.

## 0.20 - 2026-11-23
- **Glass: refraction and dispersion.** A new *Refraction (glass)* section on every material: Transmission, **IOR** (water 1.33, glass 1.5, diamond 2.42), **Dispersion** (rainbow fringes) and a **Tint**. Roughness frosts it.
  - **Ray traced:** real refraction in and out of the glass, with exact Fresnel reflection, rough (frosted) glass and dispersion. Each path picks a colour and bends by its own IOR. Shadows pass through the glass. Going in and out of glass doesn't use up the bounces.
  - **Real time:** what's behind the glass is bent by the surface, split by colour for dispersion, blurred when rough and tinted, with Fresnel reflections at the edges.
  - **New presets:** Glass, Crystal / diamond (dispersion), Water.
- **Floor = bottom colour** (Background & floor, on by default): the floor takes the background's bottom colour, shaded the same, so they always match. Only shadows and the spotlight show on it. Turn it off to pick the floor's own colour and lighting as before.
- **Right-hand panels in two stacks:** Visuals and Lights on top; Materials, Render and Physics below. Every tab's name now fits instead of hiding behind arrows. Rendering uses two stacks too. The layout file is new (`stager_layout_20.ini`).

## 0.19 - 2026-11-23
- **Rig controls** (Rigging Toolkit):
  - **Curve controls:** circle, square, cube, sphere, four arrows, diamond and cross. Each has a size, a colour (with *Left blue / Right red / Centre yellow* buttons), the axis it faces and a name.
  - Click a control in the viewport to select it (its name pops up on hover). W / E / R move, turn and scale it.
  - **Controls are parented** like Maya: each one is relative to its parent. Turn the spine and the arms follow.
  - **Constraints** to joints: parent (move + turn), orient (turn), point (move).
  - **IK handles** on two-bone chains (arm, leg), with a **pole vector** control for the elbow / knee.
  - **Keys:** controls key like any object (S, Shift+W / E / R, Auto key, Graph Editor) on their local move / turn / scale, so a rig can be animated in Stager.
  - **Zero** puts a control back where it was built and **Reset pose** does all of them. *Rig drives the skeleton* turns the rig on / off over the clip.
  - Controls show only in the viewport, never in renders. The rig is saved with the scene and works with undo.
- **Auto-Rig (biped):**
  - One click builds global, COG, spine, neck, head, clavicles, arms (FK, or IK with poles), legs (IK with poles, or FK), fingers (thumb included) and toes.
  - Optionally it adds FK controls on other chains (hair, tails, capes).
  - It reads Mixamo, Unreal, HumanIK and Advanced Skeleton names, sizes the controls to the character, and colours them right side red, left blue.
- **Add a control:** pick any joint (filterable list), a shape and a constraint.

## 0.18 - 2026-11-23
- **Rigging Toolkit** (Window > Rigging Toolkit, or the new **Rigging** workspace):
  - **Bind Skin:** binds a static mesh (prop, shape, Quad Draw mesh) to the character's skeleton by closest distance to the bones. Set max influences (1-4) and falloff (soft to stiff). It binds in the current pose. **Unbind** freezes a skinned mesh as it stands.
  - **Paint Skin Weights:** pick a joint from the list (filterable; unused joints say so), then paint. Operations are Replace / Add / Scale / Smooth, like Maya, with value, radius and strength. In the viewport, Ctrl paints 0 and Shift smooths. White means fully on the joint.
    - Taking weight off a vertex hands it to the other joints on it. If there are none, it goes to the joint's parent.
    - Each vertex keeps at most 4 influences and stays normalized.
  - **Flood** (the operation over the whole mesh), **Prune** (drops weights under 0.01) and **Mirror** (+X to -X or back; left / right joints are swapped by name, e.g. Left/Right, _L/_R).
  - Every stroke and button is one undo step. Weights and bindings are saved in the scene file.
- **Right-click a mesh:** *Paint skin weights* (skinned) or *Bind skin* (static).

## 0.17.1 - 2026-11-23
- **Default layout:** the Timeline sits on top with the **Graph Editor** (and the Sequencer as a tab) right under it, so you can scrub and edit keys at the same time. The Showcase and Animation workspaces both use it.
  - The layout file is new (`stager_layout_17.ini`), so the first launch starts with this layout.

## 0.17 - 2026-11-23
- **Modeling** (Maya-style, on any mesh, skinned ones included, edited in their pose):
  - **Component modes:** Object **F8**, Vertex **F9**, Edge **F10**, Face **F11**, from the right-click menu, or from the Modeling Toolkit.
  - **Selecting:** click, drag a box, Shift toggles, Ctrl removes, Ctrl+Shift adds. Double-click an edge for its loop. Grow / shrink with **>** / **<**.
  - Only what faces you can be picked; X-ray (wireframe) picks through.
  - **Soft select** (**B**): falloff radius (B + middle-drag), with Smooth / Linear / Sharp curves and Maya's yellow-to-red colours.
  - **Move / rotate / scale** (W / E / R) with Maya's tool settings: axis orientation (World / Object / Normal) and step snap for each tool.
  - **Tools:**
    - Extrude (Ctrl+E; faces, kept together or each on its own, and border edges)
    - Bridge (two border loops or two faces, with divisions)
    - Insert Edge Loop (click an edge, at the spot you click)
    - Merge (by distance, or to center)
    - Fill Hole, Delete (vertices, edges dissolve, faces), Flip, Relax
  - Quads stay quads. The smooth preview still works after editing.
  - **Every edit is one undo step.** Edited meshes are saved inside the scene file.
- **Quad Draw:** retopology on a mesh's surface.
  - Click to place dots; Shift+click between four dots or points to make a quad (three for a triangle).
  - Drag to move dots and points; Ctrl+click deletes. It draws into a new *QuadDraw* mesh.
- **UV Editor** (Window > UV Editor, or the Texturing workspace):
  - Shows the mesh's UVs over its texture (or a checker).
  - **Project:** planar X / Y / Z, cylindrical, spherical, automatic.
  - **Arrange:** layout (packs the shells into 0-1), relax, normalize, rotate 90, flip U / V, select shell.
  - **Editing:** click or box-select UVs; drag to move, Shift+drag to scale, Ctrl+drag to rotate.
  - Projections apply to the selected faces, or to the whole mesh.
- **Texture painting:**
  - Paint the base colour straight onto the mesh (a 3D brush with colour, radius, strength and hardness; `[` and `]` change the radius), or in the UV Editor.
  - A material without a texture gets one, at 512 to 4096 px.
  - Painted textures are saved as PNGs in Stager's paint folder and load with the scene. Each stroke is one undo step.
- **Undo works across tools now:**
  - Adding shapes or props no longer wipes the history (older steps hide them again).
  - Cloth and smear paint strokes, Fill / Clear / Invert / Smooth and Pin top can be undone.
- **Graph Editor: weighted tangents.** Turn on *Weighted* and drag a handle longer or shorter to change the ease (Alt: angle only). Off, handles only set the angle.
- **Materials, laid out like Marmoset:**
  - **Surface** and **Texture Maps** always show.
  - **Fold-outs** (lighter bars): Hair strands, Coat, Subsurface, Translucency, Fuzz, Iridescence, Fresnel, Emission, Transparency, Outline.
  - **Shading model:** every material has the same settings. A *Shading model* menu picks Standard / Hair / Stylized hair, and what a model doesn't use is greyed out instead of missing.
  - **Normal maps** can flip X, Y (DirectX) and Z.
- **Hair:**
  - Less shiny (a softer, more realistic sheen).
  - The Hair preset sets subsurface, and the Subsurface section shows its values, so the two stay in sync.
  - Fuzz now works on hair.
- **Mesh settings** in the Outliner's Details: subdivision, smoothing, **Show back faces** for each mesh, and the scene's backface culling.
- **Lighting setups change only the lights.** The background, floor and floor shadow stay as you set them.
  - Shadow strength is 1 by default.
  - The rim light now sits at 150 deg.
  - Studio's key light is gentler (1.3).
- **Backgrounds:** *Light grey* is gone from the menus, and *Seamless white* is now **Off-white**, a soft light grey.

## 0.16.3 - 2026-11-23
- **Graph Editor:**
  - **Auto key** is on its toolbar too. It's the same switch as the Timeline's and turns red when on.
  - Attribute names sit on the left, outside the value fields (like Maya's Channel Box), and the list is wider.

## 0.16.2 - 2026-11-23
- **Navy (Reel):** the floor is now dark navy blue instead of blue-grey, for both the Reel preset and the Navy background.

## 0.16.1 - 2026-11-23
- **Clay roughness:** the slider still goes from 0 to 1, but it now covers a rougher range (0 is satin, 1 fully matte), so clay never looks wet. The default is 0.3, a soft matte. Scenes saved earlier look a little rougher.

## 0.16 - 2026-11-23
- **Lighting setups reset:** Studio, Dramatic, Soft, Anime and Reel are back to how they were before 0.15, and so is Seamless white. *Floor > Match background* stays as an option (off).
- **Keyframes for camera, lights and objects:**
  - **S** keys the selection; with nothing selected it keys the camera. **Shift+W / E / R** key only move / turn / scale.
  - **, and .** jump between keys. Keys show as red ticks on the time slider.
  - **Key** and **Auto key** (red when on) are on the Timeline. With Auto key on, changing a value that has keys keys it at the current frame. With it off, a change holds until you go to another frame (like Maya).
  - What can be keyed:
    - the camera: aim, orbit, tilt, distance, lens, focus distance
    - the character, meshes and added characters: translate, rotate, scale
    - key / fill / rim: intensity, turn, height, softness
    - added lights: position, turn, tilt, intensity, range, cone, colour
  - A still scene with keys gets a 5-second timeline; keys past the end make it longer.
  - Keys are saved with the scene, work with undo and render to video.
- **Graph Editor** (Timeline > Graph Editor, or Window):
  - **The list on the left:** the selection's attributes with their values, a key diamond to set or remove the key at this frame, and a tick to show the curve.
  - **The graph:**
    - Click or box-select keys (Shift adds, Ctrl toggles), then drag them: whole frames in time, free in value; Shift locks it to one direction.
    - Drag the yellow handles to shape a tangent.
    - Del deletes keys. Wheel zooms (Shift: time only, Ctrl: values only), middle-drag pans, F frames the selected keys and A frames everything. Click the top strip to scrub.
  - **Tangents:** Auto (smooth without overshoot), Spline (keeps your handles), Linear, Flat, Stepped.
  - The selected key's frame and value can be typed in. *All keyed* shows every curve in the scene.
- **Default scene:** Stager opens with the sample character (Jigsaw) in clay with slightly lower roughness. *New stage* gives one clay ball. The demo spheres and the cloth demo are still in File > Demo scenes.
- **Workspaces show only what the job needs:**
  - **Modeling:** a bigger viewport with Visuals and Materials; no timeline.
  - **Animation:** a tall bottom area with the Graph Editor, the Sequencer and the Timeline.
  - **Texturing:** Materials and the viewport.
  - **Rendering, Lighting, Physics:** only their own panels.
  - The Window menu brings back any panel.
- **Physics panel, simpler:**
  - **One row:** Simulate, Live, Reset, Bake, Clear.
  - A one-line hint when nothing moves yet.
  - **Cloth:**
    - **Make <mesh> cloth** for the selected mesh.
    - **Pins:** black paint pins cloth to the skin and white hangs loose. The paint panel has *Pin* and *Loose* brushes, and *Pin top* pins a cape's collar or a skirt's waist in one click.
    - **Fabric:** Silk, Cotton, Denim, Leather or Rubber, with the sliders under Advanced. Maya colour-set options are under *Weights from Maya*.
  - **Hair & tails:** joint names, stiffness and bounce.
  - **Colliders:** the body, the floor, and spheres / capsules you add.
  - **Wind & gravity.**

## 0.15 - 2026-11-22
- **Sequencer, reworked:**
  - Clips sit anywhere on the track. A new clip goes at the end, so clips no longer cut into each other when you add them.
  - **Drag** a clip to move it. It snaps to whole frames, to the edges of the other clips, to 0 and to the playhead (hold Alt to snap to frames only).
  - **Drag a clip's edges** to trim it.
  - Where two clips overlap they **crossfade**. The track shows the overlap and its length in frames.
  - The **clip chips** above the track: click one to add it at the end, or drag it to any spot on the track. Drop a clip onto one already on the track to **swap** it. Animations in the Outliner can be dragged in too.
  - **Right-click a clip:** *Change clip*, *Snap to the clip before*, *Duplicate*, *Reset trim*, *Remove* (also the Del key). The details row has the clip, its start frame, in / out, speed, loops and Continue.
  - **Length** sets the track's length, or drag the end marker. Gaps hold the last pose.
  - Zoom with Ctrl + mouse wheel. Scroll with the mouse wheel or a middle-drag. *Fit* shows the whole track.
  - Sequences saved by 0.14 open with their clips one after another, as before.
- **Lighting setups:**
  - **Studio** is a dark navy backdrop with a lit, gridded blue-grey floor fading to the horizon, plus a crisp three-point light. New scenes start with it.
  - **Soft** is a single soft key (fill and rim off) on grey. Its grey grid floor melts into the background.
  - **Dramatic** is gone.
  - The key light is crisper by default (softness 1.2 deg).
- **Floor > Match background:** the floor shows the colour you picked whatever the lights do, so it always blends with the background. Only shadows and the spotlight darken it. It's on in Soft. Off, the floor is lit by your lights as before.
- **Backgrounds:** *Seamless white* is gone from the menus. Dark studio, Light grey, Navy and Custom remain.
- **Drag materials onto meshes** (like Marmoset): drag a material ball from the Materials panel onto the viewport to put it on the part under the mouse (hold Shift for the whole mesh), or onto a mesh in the Outliner.
- **Overwrite warning:** before a video, PNG frames or a still would replace existing files, you can pick *Overwrite*, *Keep both* (adds _2, _3... to the name) or *Cancel*.
- **Smear mask:** paint where the motion smear can stretch a mesh. White smears, black never smears (a face, a weapon). Use *Paint where it smears* in Motion smear, or *Paint smear mask* in a mesh's right-click menu. It's stored as a colour set, so it's saved with the scene and follows the smooth preview.

## 0.14.1 - 2026-11-22
- **Animations from Maya:**
  - Empty takes are skipped: Maya / Mixamo add an extra "Take 001" or "Default animation" with no keys. Before, those became clips, and when one came first Stager played it, so nothing moved.
  - A take with no time range uses the range of its keys.
  - A file with takes but no keys on its joints says so, and how to fix it: in Maya's FBX export, turn on **Bake Animation** (it bakes what the rig controls do onto the joints).
- **Tidier Animations list:** an imported file with one real take is named after the file ("Walking", not "Walking / mixamo.com"). Clips can be **deleted** (Del, the right-click menu, or *Delete clip* in the details), and the deletion is remembered in the scene. Right-click also offers *Add to sequence*.

## 0.14 - 2026-11-22
- **Sequencer** (a panel next to the Timeline, or Window > Sequencer): stitch animations on a character's track, like Unreal's Sequencer.
  - **+ Add clip** puts clips one after another (walk, then run, then jump), and **Import animation** brings in more.
  - **Per clip:** trim in / out (frames), **blend** (frames of crossfade from the clip before), speed, loops, and move earlier / later or remove.
  - **Continue** (on by default): the character carries on from where it is, through loops and into the next clip, instead of snapping back to where each clip was made.
  - Each character has its own track: pick the main or an added character at the top, or select it.
  - *Play the sequence* switches between the track and a single clip. The Timeline's Clip menu shows "Sequence" too.
  - Saved in scenes, works with undo, renders, and the web viewer.

## 0.13 - 2026-11-22
- **Follow a joint (props in hands):** any object can follow a joint over time: a sword in a hand, an arrow that's let go. In its details, pick the joint at a frame; pick *Nothing* later to let go. Moving or rotating it by hand keys its offset at that frame (auto-key), and offsets blend between keys. Includes *Snap onto joint* and *Key here*, red key ticks on the time slider, and export to the web viewer. This is the groundwork for rigid bodies (next).
- **Lighting fixes:**
  - **The floor is lit by the real lights:** key with its shadow, fill, rim, added lights, sky / HDRI. *Floor reach* sets how far it goes; all the way right is endless (no visible edge). The spotlight pool is optional.
  - **Shadows no longer cut off at the head:** the shadow area fits the skin (hair, top of the head), not just the joints.
  - **No more jitter:** lights, shadows and their handles use a steady stage box over the whole clip.
  - **Much softer lights:** key softness up to 60 deg, wide soft penumbras (32 taps when wide), area light sizes up to 5 m.
  - Defaults: key about 25% dimmer, a lighter Dramatic floor, and off-white clay.
- **Light types:** Point, Spot, Sun and the new **Area** (a soft panel lighting one way). Each has its own icon (bulb, cone, sun, panel). Change the type in the light's details or its right-click menu.
- **Viewport:** **Shift+A** opens the Add menu at the mouse. **Right-click** (without dragging) opens a menu for what's under the mouse:
  - a mesh: frame, hide, lock, smooth, material, cloth, delete
  - a light: type, on / off, aim, delete
  - an added character: animation, remove
  - empty space: add, frame
- **Materials:**
  - **New maps:** Scatter, Translucency and Fuzz.
  - **Channel picker** (R / G / B / A) on roughness, metallic, AO, opacity, translucency and fuzz maps.
  - Any slot can reuse an image already loaded, e.g. roughness from the base colour's alpha.
  - The opacity map works with the Opacity slider too.
  - **Realistic hair** has subsurface and translucency now: back-lit hair glows. The hair preset turns it on.
- **Camera lens:** **depth of field** (focus on the model or at a distance, f-stop) and **lens flare** (ghosts, halo, streak).
- **Frame rate you can feel:** playback steps whole frames like Maya, so 12 fps looks like 12 fps. *Smooth playback* in Preferences blends between frames instead. The fps menu can **re-time**: keep frame numbers and the motion speeds up or slows down.
- **Video:**
  - Sharper MP4: HD colour (BT.709) with chroma averaged over 2x2 pixels, done by Stager, plus High profile, quality-based encoding and a higher bitrate. Thin lines and flat cel colours stay crisp.
  - **Seamless loop** (on by default): leaves out the repeated last frame.
  - A **"Render finished - saved: ..."** message, and the taskbar flashes.
- **Web viewer, Marmoset style:**
  - **Inspect modes:** lit, albedo, normals, roughness, metalness, AO, UV checker, clay.
  - **Shift-drag** turns the lights.
  - An **Info** panel: triangles, vertices, materials and texture thumbnails.
- **Workspaces:** new *Lighting* and *Physics* workspaces, and a **Window** menu with every workspace and panel.
- **Physics:** helper joints (correctives, twists, pec / delt / bulge, face helpers) no longer get body colliders. Their skin belongs to the main joint above.
- **.stage files** show Stager's icon and open on double-click. Stager registers itself quietly at start, for your user only.

## 0.12 - 2026-11-22
- **More than one character:** Import into a scene that has something now offers *Add as a character*: skeleton, skin and its own animation, with its own Outliner section (*Character 2*, ...). Move / turn it with the gizmo; pick its clip or *Import animation onto this character* in its details. It plays on the same timeline, looping if shorter. Also Add > Character > *Add another character*. Saved in scenes and stages, and exported to the web viewer.
- **Subsurface, rebuilt (Marmoset-style):** *Scatter* (colour, depth) now works on every light, and each colour wraps by its own amount, so the light-to-shadow edge goes warm like skin. Shadow edges soften and take the scatter colour. New **Translucency** (colour, depth in cm): light passing through thin parts. In real time it uses the real thickness towards the key light, read from its shadow map, so ears and fingers glow while thick parts stay dark. Ray traced sends light through the object for real. The Skin preset uses both.
- **Opacity slider** (Material > Transparency): see-through without a map. Real time blends it (inside faces first); ray traced lets light through; the web viewer blends it too.
- **Glowing materials light their surroundings in real time:** each emissive object becomes a light at its centre (sized to it, its colour, tinted by its emissive map). Per material: *Lights nearby objects*. Ray traced already did this.
- **Ink lines in Ray traced** (Outlines > *In every renderer*): drawn over the ray-traced image with a quick depth pass.
- **Wireframe:** lines behind other surfaces stay hidden (the depth offset was a fixed amount that grew to centimetres at normal distances; it's now 0.15% of the distance). *Wire opacity* is in Visuals > Display and the Shading menu.
- **Ortho grid:** front / side orthographic views show a grid in the view plane (behind everything) with the ground line and centre line, like Maya.
- **Timeline, Maya layout:** the frame bar is the first thing in the panel (no tab on top), with the current frame and the playback buttons beside it. Range, fps, loop and speed are below it. New playback icons in the toolbar's style (play is green).
- **Reel:** the *Navy (reel)* background turns the floor on. The floor and its spotlight fade by distance from the model, not from the camera, so pulling the camera back no longer dissolves the stage.

## 0.11 - 2026-11-22
- **Animation import: feet and shoulders.** Mixamo clips no longer tip the feet toes-down or hunch the shoulders. Only the limbs (arms, hands, fingers, legs) are now lined up to the source's rest pose; that's where A-pose vs T-pose really differs. Feet, toes, clavicles, spine, neck and head follow the motion from your own bind pose. Before, they copied where Mixamo's auto-rig placed its joints: its ankle-to-toe bone is 18 deg steeper than a UE skeleton's, and its shoulder joint sits at a different angle.
- **Add > Shape:** cube, sphere, cylinder, cone, torus and plane (quads, UVs, real sizes). Each is set on the floor beside the character and works with smooth preview, materials and wireframe.
- **Add > Prop (placeholders):** sword, knife, bo staff, bow (with string) and pistol, each one object with steel / leather / wood / brass materials. Real assets will replace them.
- **Outline (ink lines) in the Material editor:** like the rest, none, or its own colour and width, for every object wearing that material. Includes a *Turn on* button when outlines are off.
- **Anisotropy direction** (hair and stylized hair materials): turns the stretched highlight on the surface, from along the strands to across them. Works in real time and ray traced.
- **Smooth preview simplified:** off / smooth / smoother (Maya's 1 / 2 / 3). It's in the viewport's Shading menu with a *Smoothing method* submenu (Catmull-Clark, PN triangles, flat) and no longer in Visuals.
- **Scene files** now record their settings layout. A scene from an older version still opens with its character, animations, objects and textures, and says so if its look settings had to be reset.

## 0.10.1 - 2026-11-22
- **Web viewer: every texture slot comes through.** It used to carry only base colour and normal maps. Now it also carries ORM (packed occlusion / roughness / metal), roughness, metallic, AO, emissive and **opacity** maps, read the same way Stager reads them. It also honours *Flip green* on normal maps (DirectX / Unreal style) and AO strength. Cut-out parts (alpha cards, stylized hair) cut out in the browser too. Images are uploaded without browser colour management, so data maps stay exact.

## 0.10 - 2026-11-22
- **Web viewer export** (File > *Export web viewer (.html)*): one web page anyone can open in a browser (desktop or phone) - orbit, pan, zoom, play / pause / scrub the current animation, turntable, wireframe, fullscreen. Like a Marmoset Viewer file: put it on your portfolio site or send it. It carries the real-time look (materials, textures, key / fill / rim lights, sky, background, toon shading and outlines). Ray tracing, look filters, smear and cloth simulation stay in Stager. Up to 900 frames; textures are capped at 2048 px.
- **Animation import fixes (UE-style skeletons with Mixamo clips):**
  - *root* and *pelvis* no longer both take the hips motion (that doubled the hip turn and threw the whole body around). The pelvis gets it; root stays put.
  - Corrective, twist, jiggle and helper joints (corr, bulge, pec, delt, lid, brow, lip, cheek, ...) are no longer matched to main bones. They hold their bind pose and follow their parent.
  - Spines and necks with a different number of joints are spread evenly: each source joint drives one target joint, and the ones in between keep their shape.
  - Thumbs: UE's metacarpal (thumb_01) lines up with Mixamo's first thumb joint.
  - Tested on Jigsaw (114 joints) with Mixamo Walking / Fast Run: 52 driven joints, worst bone direction 20 deg off the source (a proportion difference at the upper spine), feet land on the floor.

## 0.9 - 2026-11-22
- **Stylized hair:** meshes without UVs get cylindrical UVs on import (tips at the bottom), so cut tips and the root-to-tip gradient work instead of the mesh vanishing. New **Show strand map** view (red = tips to roots, green = across a clump). Default colours are now brown roots to pale blond tips.
- **Painted-cel shading (Stylized):** **two shadow tones** (a deeper core / cast-shadow tone and where it starts), **light colour in shade**, and every light's own size / softness now sets how soft its edge is.
- **Stylized renderer:** rim **softness** and **colour**; Sky can be hidden from the Outliner (its eye), so hiding every light really leaves the model dark.
- **Outlines (ink lines)** have their own Visuals section and work in the Real-time renderer too: width, colour, **hand-drawn** pressure wobble, thinner with distance. **Per object** (Details > Outline): like the rest, none, or its own colour and width.
- **Look filters** (Visuals > Look filter, and the Renderer menu): Painterly (Kuwahara), Halftone, Posterize, Ink & paper, Comic dots (Ben-Day + ink lines), plus Bloom and Paper grain.
- **Lights:** Key / Fill / Rim can be deleted (Del or right-click in the Outliner) and brought back from *+ Add light*; each light has its own **Follow the model** switch.

## 0.8 - 2026-11-22
- **Stages (.stage):** File > Save stage writes one file holding the scene and every file it uses (character, animations, objects, textures, HDRI). Send it to anyone with Stager; it opens exactly the same. Double-click support: Preferences > Interface > *Open .stage files with Stager*. The window title shows the open stage.
- **Materials:** **Fuzz** (sheen: velvet, cotton, peach fuzz) and **Iridescence / thin film** (soap, oil, beetles, anodised metal) - exact when ray traced, lighter in real time. New presets: Velvet, Iridescent (soap / oil), Iridescent metal; Cloth now uses fuzz. **Delete a material** with the x on its thumbnail. The Shading combo is gone (presets set it).
- **Lighting panel rebuilt** (was "Lights"): Setup + how lights move, one row per light (on/off, colour, brightness; click to edit), Sky light (None / Studio / HDRI), Background & floor (moved here from Visuals; "Light pool" is now *Floor spotlight*), Shadow quality.
- **Motion smear** (Visuals): fast-moving parts stretch back along their motion in jagged bands, like 2D smear frames - automatic, with strength, trail length, threshold, jaggedness and band density.

## 0.7 - 2026-11-22
- **Timeline, Maya-style:** a time slider with a tick per frame and numbers, a current-frame field, a **playback range** bar (drag the ends / middle, or type start and end), a **frame rate** menu (12-120 fps or the file's own), playback buttons next to it.
- **Viewport menus regrouped:** View (camera, ortho, lens) / Shading / Renderer / Lighting / Show.
  - **Shading** like Maya: Wireframe (4), Shaded (5), Textured (6), Wireframe on shaded, Clay; **components** (vertices, edges, faces) on the selected mesh.
  - **Smooth preview** (1 / 2 / 3 keys) with **Catmull-Clark** (quads, like Maya / Marmoset), **PN triangles** and **Flat** modes. The mesh itself isn't changed.
- **Stylized renderer uses the lights:** key colour and intensity, fill, rim and every added light shade the toon look.
- **Lighting setups are separate from the renderer:** presets only change lights / sky / background. New **Sky lights the model** switch (turn it off to light only with your lights or an HDRI). Loading an HDRI shows it as the background.
- **Lights: fixed / follow camera / follow model** (turn with the character).
- **Several objects in a scene:** Import (Ctrl+I) asks *Add to the scene* or *Replace the character*; objects get their own Outliner list.
- **Physics panel** explains itself (what moves, what it bumps into, forces, playback) in that order.
- **Workspaces** (top right): Showcase, Modeling, Animation, Texturing, Rendering.
- **Performance:** flip-model swap chain with one queued frame (smoother pacing), *Frame rate: monitor / unlimited* in Preferences, less work per frame.
- **Help > Save animation import report** lists how every joint was matched.
- Wireframe is opaque by default (opacity is in Preferences).

## 0.6 - 2026-11-21
- **Scene files:** File > New scene (empty, Studio preset), Open (.stager / .fbx / .obj), Open recent, Save / Save as (Ctrl+N / O / S). **Package scene for sharing** copies every file used into a `_files` folder next to the scene.
- **Props:** File > Import prop - static meshes (no skin) added next to the character.
- **Animation import fixed:** units are converted per file (Maya cm rigs vs Mixamo files no longer scramble), rest poses are matched (A-pose / T-pose, files without a bind pose), Unreal 5 finger names (index_proximal_l...) match, and helper / corrective joints hold their bind pose. **File > Export animation (FBX)** writes the skeleton with a key per frame to compare in Maya.
- **Cloth:** simulates a reduced point set (Physics > Cloth > Resolution, default 800 per mesh) that the full mesh follows; **cache / Bake** (playback replays it, green strip on the timeline); tighter body colliders and full-resolution collision; **paint cloth weights in the viewport** (Details or Physics > Paint).
- **Footer:** coloured FPS, physics time (click to pause physics), triangle and vertex counts with commas.
- **Viewport:** orthographic views from the axis widget (orbit to leave, 5 toggles); box select (drag, Ctrl adds); Alt+left / middle orbit, Alt+middle / Shift+middle pan; light / collider / camera icons (click to select) and a fading icon on whatever you select; lights rotate with the gizmo; grid stays visible far away; no shadows seen from under the floor.
- **Wireframe** shows quads (polygon edges), no longer clips up close, has colour / opacity always visible and a *Wireframe in renders* option.
- **Edit > Preferences** (Ctrl+,): interface size, grid opacity / reach, gizmo size, joints, snapping (steps or world grid, rotate step), orbit / zoom speed, cache memory, performance. Gizmo size left the toolbar.
- **Outliner:** Shift+click range select, Delete (menu or Del) works on meshes and multi-selections.
- **Tooltips:** icons show their name at once; hold Ctrl for details.
- **Visuals** is the first tab; style is Real-time / Ray traced / Stylized.
- **Outliner:** right-click a mesh to convert it to cloth (or stop) and paint its weights; the character row shows the file's name; the preset's Key / Fill / Rim lights have an on/off eye, are fully editable, and right-click (or Details) resets one to the preset's values.
- **Materials:** the preset box shows the applied preset; Stylized hair no longer cuts away hair meshes (tip cut starts at 0).

## 0.5 - 2026-11-21
- **Renamed to Stager** (`bin\Stager.exe`). Settings and layout files are now `stager_settings.ini` / `stager_layout.ini`.
- **Ray traced mode** (Visuals > Style & renderer, the toolbar, or the Style dropdown): a progressive GPU path tracer. It gives soft shadows from every light's size, real reflections and bounce light, and the image refines while nothing moves. It has bounce, resolution-scale and sample controls. Renders use *Render samples* per frame. It warns you the first time, and on integrated GPUs it starts at half resolution.
- **Icon toolbar** under the menu bar for the most-used actions: select / move / rotate / scale, pivot, grid and vertex snap, gizmo size, import, add light / camera / collider, snapshot, wireframe, subdivide, joints, grid, frame, ray tracing, render, still, undo / redo. Shaded icons in the logo's style.
- **Gizmo:** size slider (and + / - keys); **hold D** (or toggle) to move the pivot like Maya; **hold X** for grid snap; **hold V** for vertex snap; **Q** for select-only.
- **Wireframe** (on top of shading, or wireframe only) and **subdivision preview** (Loop, levels 0-3, per mesh or all). Subdivision keeps skinning and cloth working.
- **Hide / lock** meshes (eye and lock in the Outliner, H / Shift+H).
- **Outliner** redesigned: **+ Add** menu with submenus (Character, Animation, Camera, Clothing, Light, Collider). Only kinds that exist show, with eye / lock toggles and no tree indentation. A **Details** section below shows the selected item's own settings: transform, pivot, subdivision, material slots, cloth, light, camera or clip.
- **Transform section** (left, under the Outliner): the one place for the selected item's settings. That covers meshes, lights (including key / fill / rim), cameras, colliders, snapshots, clips and groups. The Lights panel no longer repeats them.
- **Groups:** Ctrl+click items of the same kind, then right-click (or press Ctrl+G) to group them. Select a group to move, rotate or scale all of it with the gizmo, and edit shared settings in one go:
  - meshes: visibility, lock, subdivision, material;
  - lights: on, intensity (keeps their balance), colour, softness, aim;
  - colliders: on, radius;
  - snapshots: visibility;
  - cameras: lens.
- **Light types:** add Directional, Spot and Omni lights (gizmo-movable, Aim at character). The Sky can be the gradient or an **HDRI image** (.hdr) with intensity, rotation, background and blur.
- **Softer shadows:** each light has a Softness (its size). Real-time shadows use PCSS, so they get softer further from what casts them; ray tracing uses every light's size.
- **New Visuals panel** for style, ray tracing, display, camera lens, background and floor, environment, stylized, joints and performance. **Lights** now holds the presets, studio lights, added lights, sky and shadows.
- **Materials:** **material balls** to pick and preview. A **Shading** choice: Standard, **Hair** (anisotropic Kajiya-Kay strands with two highlights and an opacity map) or **Stylized hair**. Stylized hair has procedural clumps, a crisp shine band, cut tips with length, variation and pointiness, a root-to-tip colour gradient and per-clump variation, all from the card UVs. Also new: **Fresnel** edge glow on any material, alpha threshold, soft edges (alpha to coverage) and material **presets**.
- **Camera lens:** chromatic aberration.
- **Sliders:** double-click to type a value.
- **Viewport dropdowns** stay open while you tick items, so you see each change.
- The **Reel** preset no longer turns on Clay, and clay is rougher by default.
- **Animation import** explains the joint count: helper joints with no partner (twist, IK, finger tips, face) are listed separately from real misses.
- The menus have no icons and no logo; the panels are a little more compact.

## 0.4 - 2026-11-21
- **Gizmo fixed:** dragging the move / rotate / scale gizmo now really moves the object. (The viewport's click catcher was stealing the click.)
- **Undo / redo:** Ctrl+Z, Ctrl+Y (or Ctrl+Shift+Z), and Edit menu. A whole slider drag or gizmo drag is one step. Stores tiny state snapshots (a few KB per step, 200 steps); snapshot poses are shared, not copied.
- **Eyedropper** next to every colour: pick a colour from anywhere on the screen.
- **MP4 video built in** (Windows Media Foundation, H.264). ffmpeg is no longer needed. Render > Format: MP4, PNG frames, or both.
- **Endless floor** with an atmosphere haze that melts into the background (no more floor edge). **Atmosphere**, **Light pool** and **Focus distance** settings. The floor can be switched on in every preset; presets keep your Floor, Clay and Textures switches.
- **Textures on/off** switch (also in Reel).
- **PBR materials:** load base colour, normal (with DirectX flip), packed ORM, roughness, metallic, AO and emissive maps per material; FBX normal / roughness / metalness / AO / emission maps load automatically. New **Coat** and **Subsurface**.
- **Live physics:** Ctrl + left-drag pulls cloth and hair. Add sphere / capsule **colliders** and move them with the gizmo while it simulates. The cloth demo's ball is now a collider that follows the ball.
- **Animation retargeting:** imports match joints by canonical name and rest pose (Mixamo onto Unreal / Maya skeletons and back). The import reports how many joints matched and which main joints didn't.
- **Outliner** tree: Character (meshes, full joint list), Animations, Cameras (FBX + saved views, look through), Colliders, Lights, Snapshots, and an **Add** menu.
- **Navigation gizmo** (top right of the viewport): shows the X / Y / Z orientation; click an axis to snap the view.
- **Viewport toolbar** turned into dropdowns: Style, Background, Show, Camera.
- **Get started** card that shows the main workflow.
- **Panels renamed:** Look is now **Lights**, Render / Export is now **Render**, Scene is now **Outliner**. Small icons on panels and menus. Section headers in semibold, settings on darker grey beneath them, labels on the left. Help is on hover over a setting's name (no more "(?)").
- The menu bar shows only the logo (click it for About). The version number sits in the status bar on the right, next to the GPU.
- Not in this version: the ray-traced style. It is planned for 0.5, with warnings for slower GPUs.

## 0.3 - 2026-11-20
- Renamed to **Stage** (`bin\Stage.exe`).
- **Physics:** spring joints for hair, tails and capes (joint-name keywords) and painted cloth (colour set: white = simulate, black = pinned), with automatic body capsule colliders, wind and floor collision. Exports replay the simulation identically.
- **Objects:** click to select; Outliner; move / rotate / scale gizmo (W / E / R) for the character, single meshes and snapshots; typed transform values.
- **Materials:** change a selected object's material or give it its own copy; new Specular slider.
- **Look:** highlight softness (global and toon); Reel preset with clay override and a lit grid floor; Navy background.
- **Snapshots:** Shift+S leaves a frozen copy of the pose (ZBrush style).
- **Import animation** onto the loaded skeleton from another FBX (matched by joint name, like Unreal).
- **Turnaround sheet** export (3, 4, 5 or 8 views, orthographic). Option to show joints in renders.
- Fixed the "2 visible items with conflicting ID" error box in the Look panel.
- **Logo** (glossy figure on a stage) as the app/taskbar icon, in the menu bar and in Help > About.
- **Blender-style off-grey theme**, and a neutral grey default viewport background.
- Help menu links to the Beginner's Guide and the documentation.

## 0.2 - 2026-11-20
- **Joints:** skeletons are drawn as Maya-style bones (right red, left blue, centre yellow) with X-ray and size options. Joint-only FBX files now display and frame correctly.
- **GPU:** uses the high-performance GPU (e.g. RTX 3050 Ti) by default instead of the integrated one. You can pick a GPU in Look > Performance (applies on restart).
- **Background:** presets Dark studio / Light grey / White / Custom; the B key cycles them.
- **Viewport toolbar:** style, background, grid, joints, X-ray, frame. G = grid, J = joints.
- **UI:** modern theme with the Segoe UI font, a status bar, closable panels (View > Panels), and minimum side-panel width.
- "Ground bounce" is renamed "Floor bounce", and every setting has a tooltip.

## 0.1 - 2026-11-20
- First release: FBX/OBJ loading, GPU skinning, realistic and stylized looks, presets, orbit and FBX cameras, timeline, turntable, playblast / high-quality PNG + MP4 export.
