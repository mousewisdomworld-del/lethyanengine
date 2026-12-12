# Lethyan Engine

A pixel-physics engine in C++20 in the style of Noita's "Falling Everything":
every pixel of the world is a simulated cell of some material, materials react
with each other through a few generic rules, and rigid bodies made of pixels
live in the same grid.

## Build

Needs CMake 3.22+, a C++20 compiler and git. Box2D and SDL3 are downloaded by
CMake on the first configure.

```
cmake -S . -B build
cmake --build build --config Release
```

This produces:

- `lethyan_game` – the game demo: a rider and a horse in a camp built out of simulated pixels
- `lethyan_sandbox` – the interactive sandbox for painting materials
- `lethyan_tests`, `lethyan_game_tests` – headless behaviour tests (`ctest --test-dir build`, or run them directly)
- `lethyan_building_review` – the building review: a street of the city buildings to walk through (not the demo)
- `lethyan_building_catalog` – renders the city building catalog to `catalog/ordaran.png` and `catalog/levencord.png` (not part of the game)

Both windowed programs have their materials built in, so each executable runs
on its own. For the sandbox, a `data/materials.ini` next to it takes
precedence, which lets you change materials without rebuilding.

Prebuilt Windows executables are in `demo/`: `LethyanGameDemo.exe` and
`LethyanEngineDemo.exe` (the sandbox), and in `review/`:
`LethyanBuildingReview.exe`.

Options: `-DLETHYAN_BUILD_GAME=OFF` and `-DLETHYAN_BUILD_APP=OFF` skip the game
and the sandbox (and SDL3, if both are off), `-DLETHYAN_BUILD_TESTS=OFF` skips
the tests, `-DLETHYAN_BUILD_CATALOG=OFF` skips the catalog tool. On Linux, SDL3 needs the usual X11 or Wayland development packages;
an installed SDL3 is used if CMake finds one.

## Game demo

The world runs 16384 cells from end to end, after the sketch of it: the sea
and the port of Ordaran on the left (west), a plain and a valley, Mount Miyr
in the middle with snow on its rocky summit, a long eastern plain, and the
limestone terraces of Levencord stepping up to the mountains on the right.
The cities themselves are not built here yet (see the review street below);
this is the land. Only a band of chunks around the ground is created; below
it the world is solid rock. Every slope can be walked and ridden. From the
camp to Ordaran's harbour takes about 70 seconds at a gallop, 2.6 minutes
running and 4.7 minutes walking.

The rider starts in a camp at the east end of the world, on a shelf above
Levencord's top terrace, with the hall at the camp's far end (a building
the rider cannot pass closes off the ground it stands on, so it is kept off
the road). The hall, the campfire, the brazier, the flag and every prop are
made of engine cells, so they are part of the simulation. Nothing wooden is
static terrain: the hall (frame, roof, banner and far wall together) and the
flag on its wooden foot are rigid bodies like the barrels, crates, chest,
bench and archery target. They stand while they are supported and tip over
when they are not, burn, and break apart when damaged. The far wall of the
hall and its windows are real cells that the rider, arrows and vials pass in
front of.

They are also solid. The rider and the horse collide with the hall's walls,
the brazier and every prop, and can stand on them; walking into a loose prop
leans on it and shoves it along, with no more force than a person (or a
horse) has, so the hall does not move. The chest is the one exception: it can
be walked through. The hall has no way in: burn or blow a hole in it.

| Input | Action |
| --- | --- |
| `A` / `D` or arrows | Walk, or ride when mounted |
| `Shift` | Run / gallop |
| `Space` | Jump (the horse jumps when ridden) |
| `E` | Open or close a door in reach; otherwise get on or off the horse (stand next to it to mount) |
| `W` / `Up` (held) | Climb the stairs you are walking into |
| `S` / `Down` (held) | Drop off the stairs you are on |
| Mouse wheel | Pick a hotbar slot |
| Left mouse or `J` | Use the item in hand: swing the sword, throw the vial at the pointer, or hold to draw the bow and let go to shoot |
| `I` | Open or close the inventory |
| `R` | Start over |
| `Esc` | Quit |

**Inventory.** A hotbar of nine slots along the bottom of the screen,
see-through while you play. `I` opens it: it turns solid, hovering over an
item shows a short description, and items can be dragged between slots. The
bow has an arrow slot of its own, shown above it while the inventory is open:
dropping a stack of arrows on the bow (or on that slot) moves the stack into
the bow, which frees the hotbar slot it came from, and the bow shoots whatever
is in it. Arrows of another kind already in the bow come out to where the new
ones were. The bow's hotbar slot shows the kind and count it holds. The rider
starts with a sword, a bow holding 32 arrows, a water vial, 12 fire arrows and
6 bomb arrows. Vials never run out; arrows do.

- **Rider and horse** are animated procedurally (`game/rig.cpp`): no sprites or
  stored frames. Limbs are placed each tick by two-bone inverse kinematics
  from the speed and stride phase, each hoof and boot is planted on the
  ground actually under it, the horse blends between walk, trot and gallop
  footfall patterns, and the cape and tail trail by how fast they are moving.
- **The sword** knocks rigid bodies, cuts grass and cloth, and flings loose
  material such as water or sand.
- **The vial** shatters when it hits anything hard (terrain, powder, a rigid
  body) above a small speed: its water and glass become ordinary cells. Liquid
  does not break it.
- **The bow** shoots further the longer it is drawn. Arrows fly under gravity
  and lodge in whatever they hit, props included (they move with the prop).
  Fire arrows set wood, straw and cloth burning where they hit. Bomb arrows
  explode on impact: the crater is deeper in earth than in stone, debris flies
  out as particles, nearby props are thrown and flammable things catch.
- The far wall of the hall, the fence, and the backdrop layers are painted
  scenery. Everything else on screen is simulated.

**Light.** The land is drawn in earthy, muted tones and lit: sky light falls
down open columns and fades into the ground below the surface, rooms under a
roof are dim, and fire, burning arrows, explosions, lamps,
lava and the glowing caps growing in the valley (bioluminescent flora) cast
bright, coloured light that spreads over everything near them and glows
softly over the sky behind. Materials give light through `light` and
`light_power` in their ini section. Light is worked out on a grid of 2x2
cells over the view each frame (`game/lighting.cpp`).

The game draws a 480x270 picture on the CPU (`Game::render`) and the window
scales it up by a whole number; `Game` itself has no window or graphics
dependency, which is what lets `lethyan_game_tests` drive it without a display.

## Buildings and the review street

`game/buildings.cpp` draws the buildings of the two cities in cells, in
cross-section, as you see the hall: you walk in front of the far wall of each
room. Every building can be entered:

- **Doors** stand in the side walls at street level (and on the upper floors
  where a balcony or an outside stair leads to them). Stand by one and press
  `E` to open or close it; open, the leaf folds back against the jamb. They
  are wood: burn them or blow them in.
- **Stairs** go up inside, a flight a storey, switching back. Walk on and you
  pass under them; hold `W` while walking into the foot of a flight to climb
  it, and `S` on a flight to drop off it. Each floor has a stairwell.
- Rooms are furnished on the far wall: tables, beds, shelves, barrels, lamps
  and lanterns that light the room, and hearths that keep a fire burning.

**Ordaran**, the dark port: a harbour warehouse, a narrow townhouse, a
merchant's house, a chapel with a bell tower, a domed exchange, the harbour
light, the pier and crane, and the castle. Dark ashlar below, and timber
upper floors that are rigid bodies (with the roof, one body standing on the
stone), steep slate and lead spires.

**Levencord**, after Ostuni, the white city: lime-washed houses with honey
tufa quoins and door frames, green shutters, flat roof terraces with white
chimneys and pots, an outside stair, a house built over an alley arch, a
palazzo with iron balconies, a Romanesque cathedral with a rose window, a bell
tower, a round tower in the town wall with its gate, and a small domed chapel.

**Skylines.** Behind each city a painted skyline in two layers, scrolling at
different speeds, makes the street look like part of a larger city: Ordaran's
castle on its hill over gabled roofs and spires with lamps in the windows, and
Levencord's white houses stacked up their hill to the cathedral, the town wall
at its foot.

`lethyan_building_review` (`review/LethyanBuildingReview.exe`) is the same
game on a street of all sixteen buildings under their skylines: the Ordaran
pier in its harbour basin and the town on a cobbled quay, then the Levencord
buildings on a pale paved street. It is a separate program from the demo; the
demo's world does not have the cities yet.

`lethyan_building_catalog` draws the same buildings flat-lit on two sheets,
`catalog/ordaran.png` and `catalog/levencord.png`, with the rider beside each
for scale.

## Sandbox controls

| Input | Action |
| --- | --- |
| Left mouse | Paint the selected material |
| Right mouse | Erase (also carves rigid bodies) |
| Mouse wheel | Brush size |
| `1`-`9`, `0`, `[`, `]` | Select material |
| `B` / `N` / `M` | Drop a wood crate / steel block / rock block at the cursor |
| `Space` | Pause |
| `R` | Reset the scene |
| Arrows or `WASD` | Move the camera |
| `Esc` | Quit |

The window title shows the selected material, frame rate, simulation time per
tick and how many chunks are awake.

## How it works

**World** (`engine/world`). A sparse map of 64x64 chunks of 8-byte cells
(material, flags, lifetime, velocity, temperature, shade). Each chunk keeps a
dirty rectangle: only cells inside it are simulated, and anything that changes
wakes its surroundings. A settled world costs nothing.

**Materials** (`engine/materials`, `data/materials.ini`). A material is a row
of numbers: phase, density, heat conduction, the temperatures at which it
turns into something else, how it burns, how long it lives. A reaction table
says what happens when two materials touch. There is no per-material code.

**Cell simulation** (`engine/sim/cell_sim.cpp`). One generic update per cell:

- *Movement by phase and density.* Powders fall and pile, liquids fall and
  spread, gases rise. A cell may swap with a lighter fluid in its way, which is
  all it takes for sand to sink in water, oil to float and steam to bubble up.
- *Heat.* Cells exchange heat with their neighbours and change phase at their
  thresholds. Lava boiling water into steam while freezing to rock, ice
  melting, steam condensing and raining back down are all this one rule.
- *Fire.* Flammable cells ignite when hot enough and next to air, heat up,
  give off flames and burn down to residue. Covered or submerged, they go out.
- *Reactions.* Whatever the table lists, for example acid eating rock.

Chunks are updated in four checkerboard passes. A cell never reaches further
than half a chunk in one tick, so all chunks of a pass run on separate threads
without locking cells, and the result is the same on any number of threads.

**Free particles** (`engine/sim/particles.cpp`). Cells that are thrown (splashes,
crumbling bodies) leave the grid, fly ballistically and are written back where
they land.

**Rigid bodies** (`engine/physics`). A body is a bitmap of cells plus a Box2D
body. Its collider is traced from the bitmap: outline (pixel-edge tracing),
simplification (Douglas-Peucker), triangles (ear clipping). Every tick:

1. Read back what the simulation did to the body's cells. Pixels that burned,
   dissolved or were dug out are removed; the collider is re-traced, and a
   body cut in two becomes two bodies.
2. Re-trace terrain colliders (chain shapes per chunk) where terrain changed
   near a body. Bodies collide with solid terrain and with powder.
3. Step Box2D.
4. Stamp each body that moved into the grid at its new position, as cells the
   simulation treats as solid. Liquid in the way is moved to the surface next
   to the body, or thrown up as a splash if the body is fast. Bodies float or
   sink by comparing their density with the liquid they sit in.

**Rendering** (`engine/render`). One texture per chunk; only the dirty
rectangle of a chunk is converted and uploaded. The engine library itself has
no graphics dependency, only the sandbox uses SDL3.

`Engine` (`engine/engine.h`) owns all of this and runs it in order;
`Engine::step()` is one fixed 1/60 s tick.

## Using the engine

```cpp
#include "engine/engine.h"
using namespace lethyan;

MaterialTable materials;
std::string error;
if (!materials.loadFromFile("data/materials.ini", &error)) { /* report error */ }

Engine engine(materials);
engine.world().ensureRegion(RectI{0, 0, 639, 383});          // create chunks
engine.world().paint(100, 50, materials.find("sand"));        // place a cell
engine.physics().createBox(200, 40, 24, 16, materials.find("wood"));

engine.step();                                                // once per 1/60 s
```

To add a material, add a `[material name]` section to `data/materials.ini`;
the file documents every field.

## Layout

```
engine/
  core/        types, RNG, job system
  world/       Cell, Chunk, World
  materials/   MaterialDef, reactions, the .ini loader
  sim/         CellSim (the cellular automaton), ParticleSystem
  physics/     contour tracing, PhysicsWorld (Box2D, pixel bodies, terrain colliders)
  render/      cell colours, ChunkRenderer (SDL3)
  app/         the sandbox and its starting scene
  engine.h     Engine: owns and steps everything
game/          the game demo: Game (rules), rig (procedural animation),
               terrain (the world), scene (the camp, the review street,
               city skylines), buildings (the city buildings), lighting,
               inventory and hud (items, hotbar, font), canvas (software
               drawing), main (window)
tools/         building_catalog (renders the catalog) and a small PNG writer
catalog/       the rendered building catalog
review/        the building review for Windows
data/          materials.ini
demo/          prebuilt Windows executables
tests/         headless tests for the engine and for the game
```

## Known limits

- Liquids have no pressure. They level out by flowing along their surface, so
  water does not rise through a U-shaped pipe.
- Terrain is static: a wooden roof whose supports burn away stays in the air.
  Only rigid bodies fall.
- Powder lying on top of a rigid body does not collide with other bodies.
- The world only simulates chunks that have been created with
  `World::ensureRegion`; there is no streaming or saving yet. Anything that
  leaves the created region is gone.
- Fast grid cells top out at 8 cells per tick; anything faster has to be a
  particle or a body.
