# Modding

GT4 SpecII Revisited reads every file through a layered file system: **the enabled mods, highest priority first, then the
disc**. A mod can replace a file of the disc or add new ones without touching the disc image. On top of plain file
replacement, the game reads text files for new cars, makers, wheels, courses and events.

This guide covers everything a mod can do in this game. Many file formats are shared with GT3 Revisited (the shared
engine, `engine/gt3r`). Where a format is the same, this guide says so and links the shared engine's guide,
[engine/gt3r/docs/MODDING.md](../engine/gt3r/docs/MODDING.md), for the long details. Everything listed here as new or
different is how *this* game reads it.

| Kind of mod | Folder in the mod | Section |
|---|---|---|
| Replaced or added disc files | `files/` | [Replacing disc files](#replacing-disc-files) |
| Texture packs | `textures/` | [Texture packs](#texture-packs) |
| PCSX2 texture packs | `replacements/` | [PCSX2 texture packs](#pcsx2-texture-packs) |
| New cars | `cars/` | [Mod cars](#mod-cars) |
| Liveries and paint colors | `liveries/` | [Liveries](#liveries) |
| New makers and dealers | `makers/` | [Mod makers](#mod-makers) |
| New wheels at GT Auto | `wheels/` | [Mod wheels](#mod-wheels) |
| New courses | `courses/` (and `files/crs/`) | [Mod courses](#mod-courses) |
| New Gran Turismo mode events | `events/` | [Mod events](#mod-events) |

Not read by this game yet: **menu music** recordings and **electric** cars. See [What is not supported yet](#what-is-not-supported-yet).

---

## Installing and managing mods

Mods are folders in `mods/` in the game's data folder. **Settings → Mods** lists them:

- **Install a mod** takes a `.zip` (dropping a `.zip` on the game's window does the same). A `.zip` can hold one mod or
  several. A mod is a folder with a `mod.ini`. A `.zip` without one is still a mod when its top level (or its only top
  folder) has `files/`, `cars/`, `makers/`, `events/`, `wheels/`, `courses/`, `textures/` or `replacements/`.
- A mod already installed under the same name is replaced after asking.
- Each mod is turned on or off **for each disc**. Where two mods change the same file, the one higher in the list wins:
  **Move up** and **Move down** write its `priority`.
- The page lists each mod's cars, makers, events and courses, with "in the game" or the reason one is left out. Check it
  first when something of yours does not show up. The log (`gt4r.log`) has the same messages.
- A mod installed, turned off or removed while the game runs adds or takes away its cars at once. A car in your garage
  from a mod that is off is kept in the save and comes back with the mod.

To share a mod, zip its folder (`my_mod/` with its `mod.ini` inside).

### Layout

```text
mods/
  my_mod/
    mod.ini
    files/          <- files that replace or add to the disc's, under the disc's own paths
      crs/my_track     <- a mod course's course file (and crs/my_track.ad, its drivers)
    textures/       <- texture pack pictures (PNG), named by the texture they replace
    replacements/   <- a PCSX2 texture pack's pictures
    cars/
      my_coupe_26.ini
    liveries/
      red_stripes/     <- livery.ini and its pictures
    makers/
      voltra.ini
    wheels/
      mesh_racer.ini
    courses/
      my_track.ini
    events/
      my_cup.ini
    models/         <- .glb bodies, rims (any folder: the .ini files name their paths)
    images/         <- thumbnails, logos, banners (any folder)
```

### mod.ini

```ini
[mod]
name = My Coupe Pack
version = 1.0
author = you
description = Two cars and a cup to race them in.
priority = 10     ; higher wins when two mods give the same file
discs = us        ; optional: the discs it is for (absent: every disc)
```

`discs` works as in GT3 Revisited ([shared guide, "Layout"](../engine/gt3r/docs/MODDING.md#layout)): disc keys or
serials separated by commas, a `!` to leave one out. Give a `files/` mod a `discs` line, because a file made for one
release can break another. Texture packs and mod cars rarely need one.

---

## Replacing disc files

Files in a mod's `files/` take the place of the disc's file at the same path, or add a file the disc does not have.
Files are stored **uncompressed**, as `gt4tool extract` writes them.

```bash
gt4tool ls game.iso piece/tuner_logo
```
```bash
gt4tool extract game.iso piece/tuner_logo work/
```
```bash
gt4tool tex game.iso piece/tuner_logo/ac.img work/png/
```

`ls` lists a folder of the disc, `extract` copies files out, and `tex` turns a picture file into PNGs to look at. For
pictures, a texture pack (below) is far easier: plain PNGs at any size, no PS2 formats.

---

## Texture packs

A texture pack's pictures go in `textures/`. Each is a PNG (any size up to 4096 a side) named by the texture it
replaces. **Save the game's textures** on the Mods page writes every car's, course's and figure's texture under its
name, and `gt4tool textures <disc> <folder> [prefix]` writes some of them (`car/lod/fdeu0006`, for one car).

A pack replaces the textures of the 3D models, the menus' pictures and the race display's pictures. The fonts are not
replaced. A menu or race display picture drawn larger than the original takes the original's place on screen. Packs
apply to what is loaded from then on.

**Settings → Display → Stretch images to 16:9** (`[video] stretch_images_to_16_9`): on **Automatic**, the pictures of
an enabled mod drawn narrow for a TV that stretches the console's picture are drawn 4/3 wider. **On** and **Off** force
it.

**Settings → Display → Texture compression** (`[video] texture_compression = on`) keeps large textures without
transparency (mod cars, texture packs) in a quarter of the video memory.

### PCSX2 texture packs

**Settings → Mods → Choose folder** registers the folder holding a pack's `replacements/` (keep that folder available
while the mod is on). **Choose ZIP** unpacks an archive into the mods with no `mod.ini` needed: `replacements/` at the
top or in the only top folder, or a copy of PCSX2's own `textures` folder (each `textures/<serial>/` becomes a mod named
after the serial). Only `replacements/` is unpacked. A `replacements/` folder inside a mod folder works too.

Both PCSX2's current picture names and its older ones are recognized. Besides the cars' and courses' textures, a pack
replaces the menus' pictures, the fonts' letters, the race display (its pictures, text and course map), the pause, pit,
result and race monitor menus, and the pictures before the menus and on the loading page. Where two mods replace the
same texture, the upper one wins. Within one mod, a picture named the game's way wins over a PCSX2 one.

To turn a PCSX2 pack into a pack named the game's way:

```bash
gt4tool pcsx2-pack game.iso "PCSX2/textures/SCUS-97328" mods/my_pack
```

It writes the mod `pcsx2_<folder>` and a `pcsx2-import.txt` listing the pictures it left out (menu, font and race
display pictures, textures the game makes while it runs and that have no dump in the pack, DDS pictures and mipmap
levels). A pack's `dumps/`, if it has one, adds textures the game changes while it runs.

---

## Mod cars

A mod car is a text file, `cars/<label>.ini`, that names a car of the disc it is made from (its **donor**) and says what
is different. Every value the file leaves out is the donor's. The car is built from copies of the donor's rows in the
game's own database ([formats/database.md](formats/database.md) "Mod cars"), so it is sold, tuned, raced, saved and
replayed like the game's own cars.

The format is GT3 Revisited's ([shared guide, "Adding cars"](../engine/gt3r/docs/MODDING.md#adding-cars)) with this
game's limits and additions. A small car:

```ini
[car]
label = my_coupe_26
name = My Coupe `26
maker = Mazda
year = 2026
price = 31500
donor = rx8_03

[body]
weight_kg = 1180

[powertrain]
power_ps = 280
```

Find donor labels with `gt4tool db <disc> cars`, or `gt4tool cardb <disc> list`.

### [car]

| Key | Values | What it does |
|---|---|---|
| `label` | a-z, 0-9 and `_`, at most 40 | the car's id; must not be a car of the disc |
| `name` | text | the name the menus and the race show |
| `maker` | a maker of the game or a mod maker | its dealer sells the car (else the donor's maker). A tuner (Spoon, HPA, Nismo, Mugen...) sells it among its complete cars; Pescarolo or Alpine among theirs |
| `year` | number | model year |
| `price` | credits | the donor's when left out |
| `category` | `normal`, `racing`, `tuning`, `concept` | |
| `donor` | a disc car's label | **required**: every part the file leaves out is the donor's |
| `model` | a disc car's label | optional: another car whose body and paints it has (else the donor's) |
| `engine_fits_donor` | a disc car's label | optional: another car whose NA tune, turbo, supercharger and intercooler upgrades the tune shop sells for this car. The parts as sold stay the donor's |
| `fit_body` | `yes` (default), `no` | stretch the body car's model to the dimensions in `[body]`, or draw it as it is |
| `allow_wing` | `yes`, `no` | whether GT Auto may fit a wing. Without it the donor's rule stays (most racing cars refuse one). `no` suits a spoiler built into the body |

### [body]

`weight_kg`, `front_weight_pct`, `length_mm`, `width_mm`, `height_mm`, `wheelbase_mm`, `front_track_mm`,
`rear_track_mm`, `ride_height_mm`, `cd`, `frontal_area_m2`. `scale_suspension` and `scale_brakes` (`yes` by default)
scale the springs and brakes for the new weight.

### [powertrain]

| Key | What it does |
|---|---|
| `power_kw`, `power_hp`, `power_ps` | the donor's power curve scaled to this peak |
| `torque_nm`, `torque_lbft` | the same by peak torque |
| `curve` | your own curve: `rpm:Nm` pairs, up to 24 (`1000:200 4000:260 7000:240`) |
| `max_rpm`, `idle_rpm` | the rev limit and idle |
| `output_pct` | the engine's output factor |
| `sound_id` | another engine sound of the disc |
| `layout`, `aspiration`, `displacement` | the spec texts the menus show |

`type = electric` is refused (see [What is not supported yet](#what-is-not-supported-yet)). The electric-only keys
GT3 Revisited reads (`rated_kw`, `base_rpm`, `regen_*`, `motor_inertia`) are accepted and ignored, so one file can serve
both games.

### [drivetrain] and [tires]

```ini
[drivetrain]
drive = FR              ; FF | FR | MR | RR | AWD
front_torque_pct = 40   ; AWD only
gears = 3.2 2.1 1.5 1.15 0.92 0.78   ; up to 11
final_drive = 4.1
reverse = 3.4

[tires]
front = 225/40R18       ; rear = ..., or size = ... for both; width and aspect in steps of 5
grip_pct = 105          ; the grip of its tires as sold
```

### [dealer]

| Key | What it does |
|---|---|
| `for_sale` | `yes` (default): sold at its maker's dealer in Gran Turismo mode. `no`: only as a prize or in Arcade |
| `list` | which dealer page: `new` (default), `legendary` (the Legendary cars) or `both`. A page the maker lacks is added |
| `thumb` | PNG: the car's icon in the car strips, the Car database and the save editor |
| `picture` | PNG: the showroom picture |
| `logo` | PNG: the name's artwork |
| `description` | the dealer page's text |
| `kit_of` | this car is a body kit of another: that car's label. `none`: it is not, whatever its name |
| `kit` | the kit's name on the dealer's page (`Kit B`); on the car itself, the name of the car without a kit (else `Stock`) |

A mod car is listed at the end of its maker's dealer and its maker's page in Arcade (where it is always available).
Pictures the mod leaves out are the body car's.

**Body kits.** Make each kit a car of its own (its own label, body, wheels and figures). The dealer then lists the car once, and
its page chooses the kit. Kits are found by name: `Kit <letter or number>` or `<word> Kit` added to the name of another car for
sale, of the same `maker` and `year`. So `Corrado VR6 IE Kit B FH1 '95` and `Corrado VR6 IE Race Kit FH1 '95` are kits of
`Corrado VR6 IE FH1 '95`. For other names use `kit_of`, which may also name one of the disc's cars. A kit whose car is not
installed is listed on its own. Arcade lists every kit as a car, and a save keeps the kit's own label.

### [opponent]

```ini
[opponent]
races = am_sunday_*, am_clubman_cup   ; races whose opponents it may be drawn among, as sold
```

Labels come from `gt4tool ai <disc> events`. A `*` at the end matches every race whose label starts so.

### [raw.\<TABLE\>]: database bytes

For anything the other sections do not cover, write bytes of the car's own rows of a database table: `BRAKE`,
`BRAKECONTROLLER`, `SUSPENSION`, `CHASSIS`, `RACINGMODIFY`, `STEER`, `DRIVETRAIN`, `GEAR`, `ENGINE`, `LSD`, `FRONTTIRE`
or `REARTIRE` ([formats/database.md](formats/database.md) has the fields).

```ini
[raw.CHASSIS]          ; the stock part's row
0x1D = 120
[raw.SUSPENSION.all]   ; the stock part and every shop upgrade
0x34 = 80
[raw.SUSPENSION.1]     ; one row: 0 the stock part, then the shop's in the disc's order
0x30:u16 = 1000
```

A value is a byte unless the offset says `:u16`. It is an error if the donor has no such part as sold.

- Use `.all` for settings that must carry over to shop upgrades: without it a value changes the stock part only.
- Keep each setting's default inside that part's minimum and maximum, because the game clamps settings when the part is
  fitted.
- Leave each upgrade's differential type and adjustment limits as they are unless you mean to replace those too.

### The body: borrowed or your own

**Borrowed.** By default the car is drawn with its body car's model (`[car] model`, else the donor's), stretched to its
length, wheelbase, width and height so the arches sit over its wheels. It keeps that car's wheels, lamps, shadow,
driver, cameras and paints.

**Your own.** `[model]` gives the car a body of its own, a binary glTF (`.glb`):

```ini
[model]
file = models/my_coupe.glb
```

| Key | What it does |
|---|---|
| `file` | the model for everything |
| `menu`, `race` | the dealers' and showrooms' model; the races' model |
| `day`, `eve`, `night` | a race's model by the course's time of day |
| `lower_mm` | move the body down (negative: up) |
| `wheel` | the default rim: a disc wheel's label or an enabled wheel pack's ([Mod wheels](#mod-wheels)). A wheel fitted at GT Auto or for a race still wins. A missing rim falls back to the body car's wheels with a warning in the log |
| `exhaust` | **new**: where the exhaust flames come out (below) |
| `wing` | **new**: where a GT Auto wing is mounted (below) |
| `driver` | **new**: `no` removes the driver figure (below) |

Each of `file`, `menu`, `race`, `day`, `eve` and `night` falls back to the others, so `file` alone covers everything.
The model follows glTF's own conventions: metres, +Y up, the car facing +Z, the origin on the ground at the middle of
the wheelbase. Use **PNG** textures embedded in the `.glb` (in Blender's glTF export, set **Images** to PNG):
JPEG textures and textures in separate files show white, and the Mods page names each one. Avoid 1-bit PNGs: save
textures as 8-bit or more.

Materials are recognized by name, as in GT3 Revisited ([shared guide, "Car models"](../engine/gt3r/docs/MODDING.md#car-models)):
`paint` or `body` takes the paint colour, `glass` or `window` is glass, `chrome` or `metal` is metal, `brake` or `tail`
lights up when braking, `head`, `lamp` or `light` is a lamp, anything else is lit with its base colour. A material in
**Blend** mode is see-through, one in **Mask** mode is cut out.

#### Paints

```ini
[paints]                 ; a body of your own's colours, in the menus' order (up to 64)
Carmine Red = #9B1B24
Pearl White = #E9E9E6
```

The paint materials take the chosen colour. A car with a borrowed body keeps the body car's paints, and the Mods page
warns about a `[paints]` section it cannot use.

When a paint is really a livery drawn in the body's own textures (`Works 75 = #FFFFFF`), its chip can have the livery's
colors. Give them in the mod's **`mod.ini`**, by the paint's name:

```ini
[chips]
Works 75 = #001B5B, #F5F5F5, #890000   ; one to four colors, the main one first
```

Keep `[paints]` to one color: more there makes the game refuse the car. Without `[chips]`, a car whose only paint is
`#FFFFFF` and that has liveries gets the main colors of its own textures. GT3 Revisited, GT4 Revisited and older versions
ignore `[chips]` and a livery's `chip`.

#### Material settings

`[material.<name>]` sets the lighting and reflection of every material whose name contains `<name>` (case ignored; the
longest name wins). It is the shared engine's section ([shared guide, "Material settings"](../engine/gt3r/docs/MODDING.md#material-settings)):

```ini
[material.paint]
specular = 2       ; one number, or red green blue
shininess = 16
reflection = 1     ; 0 to 1; 0 removes the pass
```

Keys: `ambient`, `diffuse`, `specular`, `emission`, `shininess`, `reflection`, `reflection_c0`, `reflection_c1`.

**This game's defaults differ from GT3 Revisited's**, because they are measured over Gran Turismo 4's 807 car files:

| Material | Without a section |
|---|---|
| paint | ambient 1, diffuse 1, specular 1, shininess 8, reflection 0.5 |
| glass | ambient 1, diffuse 1, no highlight, reflection 0.5 |
| chrome, metal | as glass, reflection 0.3 |
| lamps | emission 1 (a brake lamp's while braking) |
| anything else | ambient 1, diffuse 1, no highlight, no reflection |

The reflection passes are weighted by the course's factors, as Gran Turismo 4 weighs its own cars, unless a section
gives `reflection_c0` and `reflection_c1`.

#### Levels of detail

A race switches cars between three levels of detail: **LOD 1** for mid-distance cars, **LOD 2** for far cars and the
rear-view mirror, and the **Car detail** setting's frame-rate budget on top. Put each level's meshes under a node whose
name starts with `LOD 0`, `LOD 1` and `LOD 2` ([shared guide, "Levels of detail"](../engine/gt3r/docs/MODDING.md#levels-of-detail-lods)).
Keep the same material names in every level.

For a body with only one level and more than 20,000 triangles, players can turn on **Settings → Display → Generate LODs
for mod cars** (`[video] generate_mod_lods = on`, off by default; used when **Car detail in races** is Original or
High). LOD 0 is never changed, and levels you made yourself always win.

#### Lamps

`[lamps]` places the lamp glows of a body of your own, as in GT3 Revisited
([shared guide, "Lamps"](../engine/gt3r/docs/MODDING.md#lamps)):

```ini
[lamps]
head = 0.62 0.62 2.07, -0.62 0.62 2.07
tail = 0.62 0.86 -2.08, -0.62 0.86 -2.08
; brake: left out, it takes tail's points. "brake =" with nothing: no brake glows
```

- `head` lists the lamps lit with the lights on (markers and a racing car's rear light too), `tail` the rear lamps lit
  with the lights on, and `brake` the ones lit while braking. Each is x y z in the body's glTF frame, a comma between
  points. A list left out keeps the body car's.
- `head_scale`, `tail_scale` and `brake_scale` size a list's glows (1 is normal; two numbers make a bar, wide and high).
- After a point, a lamp can add `faces x y z`, `across x y z`, `scale a [b]`, `test x y z`, `color r g b` (0 to 1),
  `power n` (0 to 32: 16 a headlamp's, 4 a tail lamp's), `fade 0|1`, `flash n phase` (pace car beacons) and
  `spoiler 0|1` (shown only with a wing fitted).
- A lamp that gives `faces`, `color` and `power` takes nothing from the body car. Otherwise it copies the body car's
  nearest lamp of its list.

`gt4tool car-lamps <disc> <car label>` prints a disc car's lamps in this form, ready to copy. Lamp glows that should only
show at night belong in `head`/`tail`, not `brake`. Keep each list short: this game drops lamp lists of more than about
six or seven glows.

#### Exhaust flames

```ini
[model]
exhaust = 0.4 0.3 -2.1, -0.4 0.3 -2.1            ; two tail pipes, flames straight back
; exhaust = 0.45 0.28 -2.15 0.05 0.0 -1.0        ; one pipe, its flame turned slightly out
```

Each exhaust end is `x y z` in the body's glTF frame (metres), optionally followed by the way the flame points,
`dx dy dz` (straight back, `0 0 -1`, without it). Up to 16 ends, separated by commas. This places the afterfire flames
and their glow on the road. Only a body of your own reads it; a borrowed body keeps its car's exhaust ends.

This needs a build made after 1.0.0-rc2.

#### The driver

```ini
[model]
driver = no
```

A body borrowed from a donor, or a body of your own, can put the donor's driver figure in the wrong place. `driver = no`
leaves the figure out, in races and replays, with either kind of body. Without the line, or with `driver = yes`, the
driver is drawn as before. This needs a build made after 1.0.0-rc2.

#### Wings and moving parts

`wing = x y z width` gives the mount (metres, glTF frame) and width of a wing fitted at GT Auto, on a body of your own.

A `.glb` can also carry a second version of the body for when a GT Auto wing is fitted: give a scene root
`"extras": {"gt3r": {"layer": "wing_body"}}` and model the complete body with the wing stays but without the stock
spoiler. For a road car with a removable spoiler, put the stock spoiler in the default body only. The two roots can
reuse the same meshes. Without a `wing_body` root, the default body is drawn in both cases.

**Rising spoilers and air brakes.** A body can use the same four moving parts as a disc car. For each part used, add a
scene root with `"extras": {"gt3r": {"layer": "speed_part_0"}}` (slots 0 to 3; `wing_speed_part_0` to `_3` for the
`wing_body`), holding the whole body with that part fully out. Reuse the same meshes in the same order and only change
the moving nodes' transforms. Levels of detail move too when every pose has the same ones; if the meshes differ, the car
stays at rest and the log says why.

The movement itself comes from the donor's controller unless `[raw.RACINGMODIFY]` changes it. For example `0x18 = 1`,
`0x19 = 60`, `0x1A = 80`, `0x1B = 10` raises slot 0 at 80 km/h and lowers it under 60 km/h, taking a second each way.
Type 6 uses slot 0 as an air brake. Type 4 uses slots 0 and 1 for the two directions of cornering and 2 and 3 for the
same with braking. This moves the model only: it does not change downforce.

### Keys this game ignores

`[car] driver_side`, `[arcade]`, `[sound]` and `[reference]` are accepted and ignored: they are GT3 Revisited's or
the checking tool's. `[dealer] picture_paint` is accepted and ignored too.

### Checking a car

```bash
gt4tool modcar game.iso mods/my_mod
```

It loads the mod's cars as the game does and prints each car's weight, power, gears and tires as the race builds them,
next to its donor's, with any error. Add `disc:<label>` arguments to compare disc cars too. `gt4tool cardb <disc> <label>
[specs | curve | parts | events]` prints a car's database rows.

### Exporting a disc car

The Car database's **Export car** button (Start) writes the car shown as a mod, `mods/cars_<disc>/`, for your other
discs: its database rows, models and pictures. A disc that lacks the car (the European disc's Vauxhalls on the American
disc) takes its rows from the export. The exported files are your disc's: keep them for your own use. Online, an
exported car is never sent.

### Saves

A save keeps a mod car by a code made from its label. With the mod removed or off, the garage leaves the car out but the
save keeps it unchanged (if it was the car you drive, no car is driven meanwhile). With the mod back, the car is there
again.

---

## Liveries

A livery is a folder in `liveries/` with a `livery.ini` and pictures, as in GT3 Revisited:

```ini
[livery]
name = Red Stripes
author = You
model = my_coupe_26      ; the car's label: a disc car or a mod car
paint = 0                ; the car's paint it goes over, from 0
```

- Each picture is a PNG named by the texture it covers, `<any name>-<key>.png`: a disc car's textures are the ones *Save the
  game's textures* writes; a mod car with a body of its own, its `.glb`'s images.
- `chip = #1E3A8A, #FFFFFF` (optional) sets the colors of its paint chip: one to four, the main color first. It changes only
  the chip, never the car. Without it the game takes one to three main colors from the livery's pictures, passing over small
  logos and the dark parts every livery of the car shares. It works them out once and keeps them in `livery-chips.txt` in the
  data folder until the pictures change.
- `color = #1E3A8A` in the same file, or in a file `liveries/<name>.ini` without pictures, is a paint color of that value with
  the finish of the paint `finish` (else the nearest in color).
- **Where they are**: when you buy a new car in Gran Turismo mode, its color page lists its liveries after its own paints, by
  name. The bought car wears it in the garage, races, replays and photos.
- **Saves**: a car's livery is kept by name (`<mod folder>/<livery folder>`), beside the save in `<save>.modliveries`; the save
  itself holds the paint under it. Without the mod the car is in that paint, and wears the livery again when the mod is back.
  So do not rename the folders of a livery you have shared.
- Not in Arcade, the Quick race, GT Auto's paint page (a repaint takes the livery off) or on other players' screens online, which
  show the paint.

---

## Mod makers

`makers/<key>.ini` (the file's name is the maker's key: letters, digits and `_`) adds a maker the game does not have. It
gets a dealer on its country's page in Gran Turismo mode, a button on its country's row of Arcade's makers' page, and its
name in the car picker and the Car database. Cars join it with `[car] maker = <its name or key>`.

```ini
[maker]
name = Voltra
country = US                                     ; JP, US, GB, DE, FR, IT, AU, KR, BE, NL, SE or ES
description = Voltra: performance cars from a mod.   ; the country page's line (default: the name)
icon = images/voltra_icon.png                    ; the country page's button, 128 x 84
logo = images/voltra_logo.png                    ; the dealer page's logo, 378 x 135
```

GT3 Revisited's `region = us` works too. A maker the game already has is not a new one: its cars just name it. The
moving picture at the top of the dealer page is left empty. A maker with `type = electric` is not loaded.

---

## Mod wheels

`wheels/<label>.ini` adds a rim to GT Auto's wheel shop, sold for Cr. 500 like the disc's. The format is the shared
engine's, so one pack works in both games. [WHEEL_PACKS.md](WHEEL_PACKS.md) walks through making one, and the shared
guide's [Adding wheels](../engine/gt3r/docs/MODDING.md#adding-wheels) and
[The rim model](../engine/gt3r/docs/MODDING.md#the-rim-model) have the full format.

- A `brand` that is one of the shop's makers (Bridgestone, BBS, Dunlop, Enkei, Falken, OZ, RAYS, Speedline, Yokohama)
  puts the wheel on that maker's list. Any other brand becomes a maker of its own after the disc's, with the mod's
  `[brand] logo` (shown 178 x 58) or its name.
- The rim is a disc rim (`model = disc:<rim>`), a file in the game's own rim format, or a binary glTF rim, which a
  `[shape]` section can reshape.
- The Car database's **Export wheels to shop** (Select) makes a car's stock wheels a wheel pack.
- A save keeps a fitted wheel by a code; with its mod off, the car shows its own wheels.

---

## Mod courses

A mod course is `courses/<label>.ini`. It is either a course file you bring, or a **recipe** that builds one from the
disc's courses.

### A course file of your own

Put the course file in `files/crs/<label>` (and its computer drivers' file in `files/crs/<label>.ad`), with:

```ini
[course]
name = My Track      ; shown in the lists (the label without it)
cars = 6             ; the most cars on it, yours included, 1 to 6 (6 without it)
surface = tarmac     ; tarmac, dirt or snow (else the base's)
```

### Course recipes

A recipe starts from a course and swaps in parts of others:

```ini
[course]
name = Tsukuba Thunderstorm
base = tsukuba               ; the start: a course label, or a file of the mod
[parts]
sky = tsukuba_wet            ; each part from another course, or from a file of the mod
environment = tsukuba_wet
[conditions]
road = wet                   ; wet or dry: the road's wet flag
like = tsukuba_wet           ; copy that course's wet look (reflections, spray)
[weather]
rain = heavy                 ; off, light, heavy, or 0..1
lightning = on
darkness = 0.35              ; 0..1
```

| Part | What it is |
|---|---|
| `scenery` | the race view's models, their visibility lists and lamp glows |
| `reflection_scenery` | what the cars reflect |
| `road_reflection` | the scenery mirrored in a wet road |
| `after_cars` | models drawn after the cars |
| `sky`, `backdrop` | the sky dome and the distant backdrop |
| `smoke` | the tire smoke picture |
| `road` | the road and everything along it: the driving line, map, replay cameras, cones, and the drivers' file |
| `billboards`, `environment`, `ambience`, `effects` | billboards; light, fog and sun; ambience sounds; glare, particles and lamp streaks |

A part's source can be a course label, a course file of the mod, or a course `.glb` (below). Without `base`, the start is
the mod's own `files/crs/<label>`. Everything the recipe does not name stays the start's, byte for byte, so `base = X`
alone gives that course unchanged. `[weather]` is drawn and played over the race only; it does not change how the cars
drive (a wet road is `[conditions] road = wet`). **Settings → Display → Weather effects** chooses how much of it shows.

The full rules are in [formats/course.md](formats/course.md#course-recipes). To see what a recipe makes:

```bash
gt4tool course-recipe game.iso mods/my_mod/courses/my_track.ini work/my_track
```

### Editing a course in Blender

```bash
gt4tool course-glb game.iso tsukuba work/tsukuba.glb
```

This writes the whole course into one `.glb` that comes back byte for byte, with its model sets as layers to look at. In
Blender, export with **glTF Binary**, **Include → Custom Properties**, **Data → Mesh → Attributes**, **Use Vertex
Color: Active** and **Data → Mesh → Loose Edges**. A layer named `scenery` without the carried-data mark (a model you
made) becomes the course's scenery; the road layer and the layout layer (start places, driving lines) can be edited too.
Use the `.glb` as a recipe part, or turn it back into a course file with `gt4tool course-import <course.glb> <out>`.
[formats/course.md](formats/course.md#the-course-as-a-glb) has the details; the shared guide's
[Building a course's layout in Blender](../engine/gt3r/docs/MODDING.md#building-a-courses-layout-in-blender) covers the
layout layer.

### Where mod courses show up

The Quick race lists them after the disc's courses, in Arcade's Single Race and in a custom race. A label the disc
already has is left out. The disc's own menus, Gran Turismo mode and mod events do not offer them, and they are not
offered online.

---

## Mod events

`events/<name>.ini` adds a series to Gran Turismo mode, in GT3 Revisited's format
([shared guide, "The file"](../engine/gt3r/docs/MODDING.md#the-file)) with this game's options. The **Event creator** on
the home screen makes these files without writing them by hand.

```ini
[event]
title = Coupe Cup
description = Three races for front-engined coupes.
league = professional        ; where the series is listed (below)
championship = yes
prizes = 20000, 12000, 8000, 5000, 3000, 1000
picture = images/coupe_cup.png   ; banner, 640 x 285
icon = images/coupe_cup_icon.png ; ticket, 296 x 132

[entry]
drivetrain = FR
max_weight = 1300

[field]
opponents = rx8_03, s2000_04, tune:fast_s2000

[tune:fast_s2000]
car = s2000_04
parts = tbk_2, computer, tir_r3

[race1]
course = tsukuba
laps = 5
[race2]
course = r_tsukuba
laps = 5
```

**`league`**: `beginner` (default), `professional` (`pro` works too), `extreme`, `japanese`, `american`, `european`,
`endurance`, `rally`, or `dealer:<key>` (a one-make series at that maker's dealer; `dealer:ford` adds the Event button
even if Ford has no events on the disc). Placement does not restrict cars: use `[entry] allowed` for that.

**The event**: `title`, `description`, `picture`, `icon`, `prizes` (credits by place), `bonus`, `points` (by place; 10,
6, 4, 3, 2, 1 without it), `base` (a race of the disc whose rules fill in what the file leaves out) and `prize_cars` (the
first is given on the map's present page once the event is won; it may be a mod car, even one not for sale). There is no
entry fee.

**`[entry]`**: `license` (R asks for the S license), `drivetrain`, `aspiration`, `cars` (`stock` or `race`), `allowed`,
and this game's own limits: `tires` (`any`, `standard`, `sports`, `dirt`, `snow`), `years` (`1970-1979`, `-1979`,
`1990-`), `min_power` (PS), `max_weight` (kg), `max_length` (mm) and `country` (`japan`, `usa`, `uk`, `italy`, `france`,
`germany`, `europe`).

**Opponents** (`[field] opponents`, or a single race's own `opponents`): a car label is the car as sold; a label of the
disc's opponents (`gt4sample_megane_20_ide_00`) is that opponent with its parts; `tune:<name>` is the car of
`[tune:<name>]` with its parts (GT3 Revisited's tune shop names, plus this game's tires `tir_n1` to `tir_r5`,
`tir_dirt`, `tir_snow`).

**`[race1]` to `[race10]`**: `course`, `laps`, `time_limit` (minutes, up to 1440), `cars` (six at most), `skill`
(Arcade's Easy, Normal or Hard pace; `professional` is Hard), `start` (`standing` or `rolling`), `tire_wear`, `catch_up`,
`grid` (`listed`: the opponents in their list's order) and `place` (`1`: you on pole).

For a rally like the game's own: `league = rally`, `cars = 1` in each race, and a dirt or snow course (dirt or snow
tires are then required). Mod events do not count towards the game's completion. Their results and prize cars are saved
beside the save, in `<save>.modevents`.

**The Event creator** keeps its events as the mod `mods/my_events/` (the banner in `pictures/<name>.png`, the ticket in
`pictures/<name>_icon.png`). **Export .zip** saves one event as a mod another player can install.

---

## Mods online

- **Mod cars travel.** In an online lobby, a player who lacks another player's mod car, but has its donor, receives the
  car's file and pictures. They are checked and installed as a mod of their own, `mods/dl-<number>/`. Anything the car
  file sets, such as `[model] exhaust` or `driver = no`, comes with it.
- **Exported disc cars are never sent** (see [Exporting a disc car](#exporting-a-disc-car)).
- **The host's car rules apply to mod cars too**: the power limit, garage cars, allowed tires and the Nitrous rule.
- **Mod courses are not offered online.** The lobby's course list is the disc's.
- `files/` mods and texture packs are each player's own: they are not sent or checked.

---

## Tools

All are `gt4tool <command> <disc> ...`. Run `gt4tool` alone for the full list.

| Command | What it is for |
|---|---|
| `ls <disc> [folder]` | list the disc's files |
| `extract <disc> <prefix> <outdir>` | copy files out of the disc |
| `tex <disc> <path> <outdir>` | a picture file as PNGs |
| `textures <disc> <outdir> [prefix]` | textures named as a texture pack names them |
| `pcsx2-pack <disc> <PCSX2 folder> <mod dir>` | a PCSX2 pack made a pack named the game's way |
| `db <disc> cars` / `courses` | car and course labels |
| `cardb <disc> list` / `<label> [specs \| curve \| parts \| events]` | a car's database rows |
| `modcar <disc> <mods folder or mod> [disc:<label> ...]` | check mod cars as the race builds them |
| `car-lamps <disc> <label>` | a disc car's lamps as a `[lamps]` section |
| `ai <disc> events` | race labels (for `[opponent] races` and events) |
| `course-glb <disc> <course> <out.glb>` | a course as a `.glb` for Blender |
| `course-import <course.glb> <out>` | a `.glb` back into a course file (no disc needed) |
| `course-recipe <disc> <mod>/courses/<label>.ini <out>` | the course file and drivers' file a recipe makes |
| `sweep <disc> courses [filter]` | race computer cars round courses to check them |

The in-game **Model viewer** and the Mods page's lists are the quickest way to look at a car or a course's status.

---

## What is not supported yet

- **Electric cars** (`[powertrain] type = electric`, makers with `type = electric`): refused. The game has no drive
  without an engine. One gear and a curve of your own come closest.
- **Menu music recordings** (`files/music/*.flac`): not read.
- **Mod courses online**, and mod courses in Gran Turismo mode or mod events.
- **Gran Turismo 4 Prologue** takes no mod cars.
