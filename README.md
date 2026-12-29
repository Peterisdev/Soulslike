# Soulslike Action RPG Demo

A third-person Soulslike combat and exploration project built in Unreal Engine 5.9. This is a personal practice and passion project created to explore, learn, and hone core game development skills — including combat mechanics, character animation, state machines, level design, and performance optimization in Unreal Engine.

[![Download Playable Windows Build](https://img.shields.io/github/v/release/Peterisdev/Soulslike?label=Download%20Playable%20Windows%20Build&style=for-the-badge&logo=windows&color=blue&cacheSeconds=300)](https://github.com/Peterisdev/Soulslike/releases/latest)

---

## 🎮 Features
- **Soulslike Combat System**: Lock-on targeting with target cycling, stamina-managed attacks and fluid character animations.
- **Stellar Blade style combos**: tap **X** for a light chain (Jab+Cross > Cross > Hook > Quad Punch) and **Y** for kicks and the uppercut, branching off every light attack (X Y Uppercut, X X Y / X X X Y Roundhouse, Y X Cross, Y Y Uppercut). The first attack raises a fighting stance that relaxes back to idle after a few seconds. Attacks step in to the target, whip into the strike, freeze on impact with a camera jolt and make the enemy flinch, and every hit rolls the Black Flash. Needs the Mixamo animations, which are only in the downloadable build (see Assets & Credits).
- **Black Flash**: punches and combo hits can land as a critical "Black Flash" — 2.5x damage, heavy knockback, a hit-stop, crackling black-and-red lightning and custom impact frames (inverted, positive and red stills with a shockwave distortion and glitch slices). Landing hits in quick succession puts you "in the zone" with a higher chance.
- **Fist Barrage (skill)**: spend skill energy to backflip, land in a T-pose and unleash three rolling waves of spirit fists, each fist leaving a cracked-glass portal, from a net in front of you onto the crowd, then finish with two huge fists slamming in from both sides.
- **Skill Energy Gauge**: a 4-segment gauge fills as you land hits and Black Flashes and pays for the Fist Barrage.
- **Health Bars & Scaling**: Elden Ring-style health bars for the player and enemies, with damage and health scaling.
- **Jump / Flight**: tap Space to jump, hold Space to take off into flight; sprint with Left Shift.
- **Dynamic Camera & Controls**: Responsive third-person camera with a lock-on pull-back, optimized for controller and mouse/keyboard.
- **Scalable Graphics**: Optimized to run smoothly across a wide range of hardware, from high-end PCs to budget systems and laptops.

---

## 💻 Requirements

### Playing the packaged build (Windows)
| | Minimum | Recommended |
| :--- | :--- | :--- |
| **OS** | Windows 10 64-bit | Windows 11 64-bit |
| **GPU** | DirectX 12 capable (Shader Model 5.0+) | DirectX 12 / Shader Model 6.0+ GPU with 6 GB VRAM |
| **RAM** | 8 GB | 16 GB |
| **Disk** | ~2 GB free (download is a single zip, see Releases) | SSD |
| **Other** | Visual C++ 2015-2022 x64 Redistributable (already present on most Windows PCs; install it from Microsoft if the game fails to start) | |

Download the zip from the [latest release](https://github.com/Peterisdev/Soulslike/releases/latest), extract it anywhere, and run `Soulslike.exe`. No installation is needed.

### Opening / building the project from source
- **Unreal Engine 5.9** (the project is associated with `5.9`; older versions cannot open it)
- **Visual Studio 2022** (17.8 or newer) with the *Game development with C++* workload, the *.NET desktop development* workload and a **Windows 10/11 SDK** — the project has a C++ gameplay module (`Source/Soulslike`) that has to be compiled
- **Git** and **Git LFS** — all `.uasset` / `.umap` / texture / audio files are stored with LFS. Run `git lfs install` **before** cloning, otherwise you get tiny pointer files instead of assets. The LFS download is roughly 750 MB.
- About **10 GB** of free disk space for the clone, derived data and build intermediates
- A GPU with DirectX 11/12 support for the editor
- No third-party marketplace plugins are required; everything used (Python scripting, State Tree, etc.) ships with the engine

---

## 🚀 Getting Started

### Running the Project in Unreal Editor
1. Install Git LFS, then clone this repository:
   ```bash
   git lfs install
   git clone https://github.com/Peterisdev/Soulslike.git
   ```
2. Right-click `Soulslike.uproject` → **Generate Visual Studio project files**.
3. Double-click `Soulslike.uproject`. When the editor asks to rebuild the missing `Soulslike` module, click **Yes** and wait for the compile to finish. (Or build it yourself: `Engine/Build/BatchFiles/Build.bat SoulslikeEditor Win64 Development -Project="<path>/Soulslike.uproject"`.)
4. Open the main combat level: `Content/Variant_Combat/Lvl_Combat`
5. Press **Play (Alt + P)** to test in the viewport.

---

## 🕹️ Controls (Default)

### 🏃 Ground & Combat
| Action | Keyboard / Mouse | Gamepad |
| :--- | :--- | :--- |
| **Move** | `W` / `A` / `S` / `D` | Left Stick |
| **Look / Aim** | Mouse | Right Stick |
| **Jump** | `Space` (tap) | `A` / `Cross` |
| **Sprint** | `Left Shift` (hold) | Left Stick Click (`L3`) |
| **Combo: light attack** | `J` | `X` / `Square` |
| **Combo: heavy attack / kicks** | `K` | `Y` / `Triangle` |
| **Basic punch / charged attack** | Left / Right Mouse Button | - |
| **Lock-on Target** | Middle Mouse Click / `Tab` | Right Stick Click (`R3`) |
| **Switch Lock-on Target** | Mouse Wheel | D-Pad Left / Right |
| **Fist Barrage** (needs 50 skill energy) | `V` | `LB` + `X` (`L1` + `Square`) |

### 🥊 Combos (X = light, Y = heavy; keyboard `J` / `K`)
| Input | Attack | Damage |
| :--- | :--- | :--- |
| `X` | Jab + Cross (two hits) | x1.0 |
| `X` `X` | Cross | x1.0 |
| `X` `X` `X` | Hook | x1.2 |
| `X` `X` `X` `X` | Quad Punch (four hits, finisher) | x2.0 |
| `Y` | Mma Kick | x1.6 |
| `X` `Y` | Uppercut | x1.5 |
| `X` `X` `Y` or `X` `X` `X` `Y` | Roundhouse Kick | x1.6 |
| `Y` `X` | Cross | x1.0 |
| `Y` `Y` | Uppercut | x1.5 |

Damage is a multiple of your Melee Damage. Press the next button while an attack is playing and it is buffered, starting the moment the current attack allows it; pushing the stick after a hit cancels the recovery into movement. After the last attack of a chain the combo can still be continued for a split second, and a fresh `X` starts a new chain.

**What the combo update adds**
- **Fighting stance**: the first attack raises a stance, which idles while you stand still and relaxes back to idle after 3 seconds without attacking (`combo.StanceTime`).
- **Auto-aim and step-in**: attacks turn towards the lock-on target (or the nearest enemy in front of you or in your stick direction) and step in, stopping so the fist ends at the enemy's surface instead of clipping through it. Too close and you step back.
- **Weight**: limbs whip into the strike, then the game freezes briefly on impact (longer on the last or heavy hit) with a short camera jolt, and the enemy's body is knocked back and tilts away from the blow.
- **Reach**: punches extend fully (jab about 110 cm, cross about 113-127 cm) with the hips and torso driving into the strike, so they still connect against enemies with real hitboxes.
- **Every hit can be a Black Flash**, punches and kicks alike, with the same chance, zone and damage as before.
- **Animation clean-up**: closed fists with proper finger curl, a stable head, smoothed natural motion, and feet kept on the ground through every attack and stance change.
- **Gamepad layout** (Stellar Blade style): `X` / `Y` combos, `LB` + `X` Fist Barrage. Parry, dodge, heal and further skills on the remaining buttons are planned.
### 🦅 Flight Mode (Superhero Flight)
| Action | Keyboard / Mouse | Description |
| :--- | :--- | :--- |
| **Enter Flight Mode** | Hold `Space` | Tap Space for a normal jump, **hold Space** (about 0.35 s) to take off into flight mode. |
| **Hover / Movement** | `W` / `A` / `S` / `D` | Move and hover freely through the air in all directions. |
| **Supersonic Flight** | `Left Shift` | Hold Shift for high-speed supersonic flight acceleration. |
| **Steer / Pitch / Yaw** | Mouse Direction | Look and steer your flight trajectory smoothly with mouse movement. |

### 🛠️ Console commands (` key, development builds only)
`BlackFlash` previews the Black Flash effect · `FistBarrage` casts the skill · `AddEnergy 100` fills the skill gauge · `bf.Chance 1` makes every punch a Black Flash · `ComboLight` / `ComboHeavy` act as X / Y · `combo.Debug 1` logs the combo system.

---

## ⚡ Performance Optimization for Low-End Systems
This project includes custom scalability profiles:
- Hardware Ray Tracing is optional; software Lumen / screen-space fallback is enabled for older GPUs.
- Virtual Shadow Maps scale down to standard Cascaded Shadow Maps on Low/Medium presets.
- Temporal Super Resolution (TSR) and dynamic resolution scaling are supported to maximize frame rate on budget hardware.

---

## 📦 Assets & Credits
- **Marketplace Assets**: 3D character models, environment assets, visual effects, and animations are sourced from the **Unreal Engine / Fab Marketplace**.
- **Spirit fist model**: "#RTJ4D Challenge - Frank Zwick" by Frank.Zwick on Sketchfab, licensed **CC BY 4.0** (see [CREDITS.txt](CREDITS.txt)). The Sketchfab page notes it is based on a CC BY-NC-SA model, so check the terms before any commercial use.
- **Combat animations**: the combo punches, kicks and fighting stance are Mixamo animations (free for use in games), retargeted to the character and reworked (grounded feet, fists, head, reach). They are included in the downloadable build only and are not redistributed in this repository, so a clone built from source has no combo animations and the combo system stays inactive.
- **Custom Logic & Design**: Gameplay systems (C++ and Blueprints), combat mechanics, the Black Flash and Fist Barrage effects and animation edits, and tuning are self-made as part of this learning project.
- *All third-party assets are used for educational and non-commercial portfolio purposes.*

---

## 📜 Disclaimer
This project is developed solely for educational and portfolio demonstration purposes.
