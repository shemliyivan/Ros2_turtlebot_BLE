# TurtleBot BLE Bridge (`turtle_ble`)

A Clean Architecture ROS 2 C++ package that implements a custom Bluetooth Low Energy (BLE) GATT Server over Linux BlueZ/D-Bus. It bridges a Flutter controller with a differential-drive robot (TurtleBot3 / `turtlesim`).

## Architecture & Nodes

The package is divided into three layers (`domain`, `infrastructure`, `nodes`) and provides three executables:
- **`ble_receiver_node`** (`main_ble_receiver.cpp`): Registers the BlueZ GATT Server (`0xFFE0` control service + standard Bluetooth SIG Battery Service `0x180F` / `0x2A19`) and LE Advertisement (`TurtleBot-BLE`, `Discoverable = TRUE`) via System D-Bus. Publishes incoming commands to `/ble_raw_packets`, pushes `/ble_feedback` notifications to `0xFFE2`, and subscribes to `/battery_state` (`sensor_msgs/msg/BatteryState`, BestEffort QoS) to expose live battery percentage (`0–100%`) over `0x2A19`.
- **`motion_controller_node`** (`main_motion_controller.cpp`): Subscribes to `/ble_raw_packets`, parses velocity frames, and publishes `geometry_msgs/msg/Twist` messages to `/cmd_vel` (real robot) and `/turtle1/cmd_vel` (`turtlesim`).
- **`ble_feedback_node`** (`main_ble_feedback.cpp`): Subscribes to `/cmd_vel`, classifies the kinematic state (`STOPPED`, `FORWARD`, `BACKWARD`, `TURN_LEFT`, `TURN_RIGHT`, `MANEUVER`), and publishes telemetry to `/ble_feedback`.

## Project Structure

```text
ros2_ws/
└── src/
    └── turtle_ble/
        ├── include/turtle_ble/
        │   ├── domain/           # Kinematics & protocol parser (pure C++)
        │   ├── interfaces/       # Abstract GATT server interface
        │   ├── infrastructure/   # BlueZ / GLib D-Bus implementation
        │   └── nodes/            # ROS 2 node headers
        ├── src/
        │   ├── domain/
        │   ├── infrastructure/
        │   ├── nodes/
        │   ├── main_ble_receiver.cpp
        │   ├── main_motion_controller.cpp
        │   └── main_ble_feedback.cpp
        ├── CMakeLists.txt
        ├── package.xml
        └── README.md
```

## BLE GATT Profile & Protocol

| Entity | UUID | Properties | Format / Example |
| :--- | :--- | :--- | :--- |
| **GATT Service (Control)** | `0000ffe0-0000-1000-8000-00805f9b34fb` | Primary | — |
| **TX Characteristic** | `0000ffe1-0000-1000-8000-00805f9b34fb` | `write`, `write-without-response` | `V:<linear>;W:<angular>` (e.g., `V:0.22;W:-1.50`) |
| **RX Characteristic** | `0000ffe2-0000-1000-8000-00805f9b34fb` | `notify`, `read` | `ACK:<STATE>;V:<v>;W:<w>` (e.g., `ACK:FORWARD;V:0.22;W:0.00`) |
| **Battery Service (SIG BAS)** | `0000180f-0000-1000-8000-00805f9b34fb` | Primary | — |
| **Battery Level** | `00002a19-0000-1000-8000-00805f9b34fb` | `read`, `notify` | 1-byte `uint8` (`0–100`, e.g., `0x53` = `83%`) from `/battery_state` |

---

## 1. Prerequisites & Dependencies

Ensure **Ubuntu 20.04 / 22.04**, **ROS 2 (Foxy or Humble)**, and the required BlueZ / GLib D-Bus development libraries are installed:

```bash
sudo apt-get update
sudo apt-get install -y \
  bluez \
  libglib2.0-dev \
  pkg-config \
  ros-${ROS_DISTRO}-rclcpp \
  ros-${ROS_DISTRO}-std-msgs \
  ros-${ROS_DISTRO}-geometry-msgs \
  ros-${ROS_DISTRO}-sensor-msgs
```

> **Official TurtleBot3 Driver (Required on the Robot):** On the physical TurtleBot3 Burger, the official ROBOTIS ROS 2 bringup driver (`turtlebot3_bringup` / `turtlebot3_node`, launched via `ros2 launch turtlebot3_bringup robot.launch.py`) must be installed and running. It interfaces with the `OpenCR1.0` board over USB Serial, consumes `/cmd_vel` commands for the Dynamixel motors, and publishes battery voltage/percentage to `/battery_state`.

---

## 2. How to Compile (Build Instructions)

### Option A: Native Build (Directly on the Robot or Ubuntu Host)

```bash
mkdir -p ~/ros2_ws/src
cd ~/ros2_ws/src
git clone https://github.com/shemliyivan/Ros2_turtlebot_BLE.git turtle_ble

cd ~/ros2_ws
rm -rf build/ install/ log/           # Optional: clean rebuild
source /opt/ros/foxy/setup.bash       # Or /opt/ros/humble/setup.bash
colcon build --packages-select turtle_ble
source ~/ros2_ws/install/setup.bash
```

### Option B: Build Inside Docker Container (`foxy_bot`)

```bash
# On Ubuntu Host:
xhost +local:root
docker start -ai foxy_bot

# Inside Docker:
cd /root/ros2_ws
rm -rf build/ install/ log/
source /opt/ros/foxy/setup.bash
colcon build --packages-select turtle_ble
source /root/ros2_ws/install/setup.bash
```

---

## 3. Prepare Bluetooth Adapter (CRITICAL: LE-Only Mode)

The robot's Bluetooth controller (`hci0`) **must run in LE-only mode (`br/edr` disabled)**. Dual mode (`br/edr le`) causes Linux/Flutter BLE scanners to misidentify or ignore the advertisement.

> **Important:** Never run `btmgmt bredr on` — it re-enables Classic Bluetooth and breaks BLE discovery.

### 3.1. One-Time System Configuration (Recommended for Raspberry Pi 3 / BlueZ 5.53)

1. Set LE-only mode in `/etc/bluetooth/main.conf` under `[General]` (must be uncommented and placed inside `[General]`, not at the end of the file):
   ```ini
   [General]
   ControllerMode = le
   ```

2. **Fix `br/edr` reappearing after reboot:** On Raspberry Pi 3 (`BCM43438`) with BlueZ 5.53, `hci0` often powers on with `br/edr` active before `bluetoothd` applies `main.conf`. Because Linux refuses to disable `br/edr` while the adapter is powered on, add a `systemd` drop-in to enforce LE-only automatically on every boot:
   ```bash
   sudo mkdir -p /etc/systemd/system/bluetooth.service.d
   sudo tee /etc/systemd/system/bluetooth.service.d/le-only.conf << 'EOF'
   [Service]
   ExecStartPost=/bin/sh -c 'sleep 2; btmgmt power off; btmgmt bredr off; btmgmt le on; btmgmt connectable on; btmgmt power on'
   EOF
   sudo systemctl daemon-reload
   sudo systemctl restart bluetooth
   ```

### 3.2. Manual LE-Only Switch (If `br/edr` Is Active After Reboot)

Check current adapter state:
```bash
sudo btmgmt info | grep "current settings"
```
Expected output: `powered connectable ... le` (**without `br/edr`**).

If `br/edr` is present, power off the controller first and switch to LE-only:
```bash
sudo rfkill unblock bluetooth
sudo btmgmt power off
sudo btmgmt bredr off
sudo btmgmt le on
sudo btmgmt connectable on
sudo btmgmt power on
```
*(Always restart `ble_receiver_node` after restarting `bluetooth.service` or toggling adapter power.)*

---

## 4. How to Run the ROS 2 Nodes

Use the same `ROS_DOMAIN_ID` in every terminal (TurtleBot3 default is `30`).

### Method 1: Quick Launch (All `turtle_ble` Nodes in One Terminal)

```bash
source /opt/ros/foxy/setup.bash
source ~/ros2_ws/install/setup.bash   # Or /root/ros2_ws/install/setup.bash in Docker
export ROS_DOMAIN_ID=30

ros2 run turtle_ble motion_controller_node &
ros2 run turtle_ble ble_feedback_node &
ros2 run turtle_ble ble_receiver_node
```
*(Stop background nodes: `pkill -f "motion_controller_node|ble_feedback_node"`.)*

### Method 2: Separate Terminals (Recommended for Debugging)

*(For Docker, attach additional terminals with `docker exec -it foxy_bot bash`.)*

**Terminal 1 — BLE GATT Server (`0xFFE0`):**
```bash
source /opt/ros/foxy/setup.bash
source ~/ros2_ws/install/setup.bash
export ROS_DOMAIN_ID=30
ros2 run turtle_ble ble_receiver_node
```

**Terminal 2 — Motion Controller (`/ble_raw_packets` -> `/cmd_vel`):**
```bash
source /opt/ros/foxy/setup.bash
source ~/ros2_ws/install/setup.bash
export ROS_DOMAIN_ID=30
ros2 run turtle_ble motion_controller_node
```

**Terminal 3 — Feedback Generator (`/cmd_vel` -> `/ble_feedback`):**
```bash
source /opt/ros/foxy/setup.bash
source ~/ros2_ws/install/setup.bash
export ROS_DOMAIN_ID=30
ros2 run turtle_ble ble_feedback_node
```

**Terminal 4 — Real Robot (`turtlebot3_bringup`) or Simulator (`turtlesim`):**
```bash
# Real TurtleBot3:
source /opt/ros/foxy/setup.bash
export ROS_DOMAIN_ID=30
export TURTLEBOT3_MODEL=burger        # burger | waffle | waffle_pi
ros2 launch turtlebot3_bringup robot.launch.py

# Or simulator:
source /opt/ros/foxy/setup.bash
export ROS_DOMAIN_ID=30
ros2 run turtlesim turtlesim_node

# Optional: test Battery Service (0x180F / 0x2A19) without a physical robot:
ros2 topic pub /battery_state sensor_msgs/msg/BatteryState "{percentage: 0.78, voltage: 12.1}" -r 1
```

---

## 5. Troubleshooting & Diagnostics

| Symptom | Cause | Fix / Verification |
| :--- | :--- | :--- |
| **`br/edr` returns after reboot** | `hci0` boots powered on before `bluetoothd` disables BR/EDR. | Apply the `systemd` drop-in or manual `btmgmt power off` sequence in **Section 3**, then restart `ble_receiver_node`. |
| **Robot not visible in scanner** | Another device (e.g., phone) is already connected — BLE stops advertising while connected. | Run `hcitool con` on the robot (must be empty). Disconnect other clients. |
| **Visible in `btmgmt`, hidden in Linux/Flutter app** | Missing `Discoverable = TRUE` in `LEAdvertisement1` (`AD flags 0x04` instead of `0x06`), or client scanning in mixed `auto` mode. | Verify `AD flags 0x06` from the client: `sudo btmgmt find -l \| grep -i -A 2 "<ROBOT_MAC>"`. Ensure client scans with service UUID filter `0xFFE0` (or `bluetoothctl --timeout 6 scan le`). |
| **Stale BlueZ cache on Linux client** | Client cached the robot when `br/edr` was enabled. | Run `bluetoothctl remove <ROBOT_MAC>`. If it persists, delete `/var/lib/bluetooth/<ADAPTER_MAC>/<ROBOT_MAC>` and `cache/<ROBOT_MAC>`, then `sudo systemctl restart bluetooth`. |
| **`pgrep -a ble_receiver_node` returns empty** | Linux truncates process names to 15 chars without `-f`. | Always check with `pgrep -af ble_receiver` and verify active advertising via `sudo btmgmt advinfo \| grep Instances` (expect `1 item`). |
| **Nodes don't communicate** | Mismatched `ROS_DOMAIN_ID` across terminals. | Ensure `export ROS_DOMAIN_ID=30` is set in every terminal and check `ros2 node list`. |