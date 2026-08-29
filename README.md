# Soulslike Action RPG Demo

A third-person Soulslike combat and exploration project built in Unreal Engine. This is a personal practice and passion project created to explore, learn, and hone core game development skills — including combat mechanics, character animation, state machines, level design, and performance optimization in Unreal Engine.

[![Download Demo](https://img.shields.io/badge/Download-Playable%20Windows%20Demo%20(v1.0.0)-blue?style=for-the-badge&logo=windows)](https://github.com/Peterisdev/Soulslike/releases/latest)

---

## 🎮 Features
- **Soulslike Combat System**: Lock-on targeting, stamina-managed attacks, dodges/rolls, and fluid character animations.
- **Dynamic Camera & Controls**: Responsive third-person perspective optimized for controller and mouse/keyboard.
- **Scalable Graphics**: Optimized to run smoothly across a wide range of hardware, from high-end PCs to budget systems and laptops.

---

## 📦 Assets & Credits
- **Marketplace Assets**: 3D character models, environment assets, visual effects, and animations are sourced from the **Unreal Engine / Fab Marketplace**.
- **Custom Logic & Design**: Gameplay systems, Blueprints, combat mechanics, and tuning are self-made as part of this learning project.
- *All third-party assets are used for educational and non-commercial portfolio purposes.*

---

## 🚀 Getting Started

### Prerequisites
- **Unreal Engine 5.8+** (or compatible UE5 release)
- **DirectX 11 / DirectX 12** compatible GPU

### Running the Project in Unreal Editor
1. Clone this repository:
   ```bash
   git clone https://github.com/Peterisdev/Soulslike.git
   ```
2. Double-click `Soulslike.uproject` to open in Unreal Engine.
3. In the Editor, open the main combat level:
   `Content/Variant_Combat/Lvl_Combat`
4. Press **Play (Alt + P)** to test in viewport.

---

## 🕹️ Controls (Default)

### 🏃 Ground & Combat
| Action | Keyboard / Mouse | Gamepad |
| :--- | :--- | :--- |
| **Move** | `W` / `A` / `S` / `D` | Left Stick |
| **Look / Aim** | Mouse | Right Stick |
| **Jump** | `Space` (press once) | `A` / `Cross` |
| **Light Attack** | Left Mouse Button | Right Bumper (`RB` / `R1`) |
| **Heavy Attack** | Right Mouse Button | Right Trigger (`RT` / `R2`) |
| **Dodge / Roll** | `L-Alt` | `B` / `Circle` |
| **Lock-on Target** | Middle Mouse Click / `Tab` | Right Stick Click (`R3`) |
| **Interact** | `E` | `X` / `Square` |

### 🦅 Flight Mode (Superhero Flight)
| Action | Keyboard / Mouse | Description |
| :--- | :--- | :--- |
| **Enter Flight Mode** | `Space` (in mid-air) | Press Space once to jump, then press **Space again in mid-air** to switch into flight mode. |
| **Hover / Movement** | `W` / `A` / `S` / `D` | Move and hover freely through the air in all directions. |
| **Supersonic Flight** | `Left Shift` | Hold Shift for high-speed supersonic flight acceleration. |
| **Steer / Pitch / Yaw** | Mouse Direction | Look and steer your flight trajectory smoothly with mouse movement. |

---

## ⚡ Performance Optimization for Low-End Systems
This project includes custom scalability profiles:
- Hardware Ray Tracing is optional; software Lumen / screen-space fallback is enabled for older GPUs.
- Virtual Shadow Maps scale down to standard Cascaded Shadow Maps on Low/Medium presets.
- Temporal Super Resolution (TSR) and dynamic resolution scaling are supported to maximize frame rate on budget hardware.

---

## 📜 Disclaimer
This project is developed solely for educational and portfolio demonstration purposes.
