# ESP32-C6 BLE Real-Time 3-Axis Motion & Telemetry Dashboard

An advanced, low-latency telemetry streaming system built for the **ESP32-C6** microcontroller using the **ESP-IDF v5.5** framework. It samples physical motion data from a **QMI8658 6-axis IMU** (via I2C) and chip temperature from the ESP32-C6's **internal temperature sensor (TSENS)**, streaming them at **40 Hz** over Bluetooth Low Energy (BLE).

The companion **Web Dashboard** uses the **Web Bluetooth API** to connect, parse, and render the real-time streams as smooth canvas charts, including a custom real-time **pedometer (step counter)** and **walking cadence (steps/min)** estimator.

---

## 🚀 Key Features

### 🔌 Hardware & Firmware (ESP-IDF)
* **High-Rate Telemetry:** Low-latency sensor acquisition and transmission loop running at **40 Hz** (25ms intervals) in a dedicated FreeRTOS task.
* **NimBLE BLE Peripherial:** Lightweight and power-efficient Bluetooth Low Energy stack acting as a custom GATT server (`GATT Service 0xFFE0` / `Characteristic 0xFFE1`).
* **Ultra-Low Latency:** Negotiates a fast BLE Connection Interval (**15ms - 30ms**) upon client connection, solving buffering and lag issues under Windows/Android hosts.
* **Auto-Detecting I2C Driver:** Auto-probes the I2C bus for the **QMI8658** sensor at addresses `0x6A` or `0x6B` (at a stable `100 kHz` clock rate).
* **On-Chip Temperature Sensing:** Integrates the ESP32-C6 hardware internal temperature sensor to monitor chip thermals in real-time.

### 📊 Web Dashboard (HTML5 / CSS3 / Canvas API)
* **Premium Glassmorphic UI:** Sleek dark-mode interface styled with vanilla CSS, custom fonts (Inter), blur backdrops, and active status badges.
* **Multi-Canvas Visualization:** Dedicated canvas charts for Temperature (with custom `°C` grids) and 3-axis Accelerometer (with reference overlays for `0.0g` and `1.0g` gravity).
* **Interactive Axis Filtering:** Checkbox controls to toggle individual X, Y, or Z axes on the motion graph.
* **Temporal Tracking:** Real-time X-axis grids showing relative seconds elapsed since connection (`0.0s`, `1.5s`, `3.0s` etc.).
* **Active Protection Banner:** Full glassmorphic blur overlays that display *"Microcontrollerul nu este conectat"* when the BLE stream is inactive.
* **Live Statistics:** Diagnostic console output and a packet rate estimator showing the exact receiving rate in Hertz.

---

## 🔄 Data Architecture & Transmission Flow

This system uses a wireless data pipeline that connects physical sensors, firmware execution, radio communication, and a web dashboard:

```mermaid
graph TD
    subgraph "1. Microcontroller (ESP32-C6)"
        IMU["QMI8658 IMU (Accelerometer)"] -- "I2C Bus (GPIO18/19)" --> Main["main.c (ESP-IDF)"]
        TSENS["Internal Temp Sensor"] -- "TSENS Driver" --> Main
        Main -- "Format to CSV: 'temp,x,y,z'" --> BLE_Host["NimBLE BLE Stack"]
    end

    subgraph "2. Wireless Transmission"
        BLE_Host -- "40 Hz BLE Notifications (Service: 0xFFE0 / Char: 0xFFE1)" --> Laptop_HW["Laptop Bluetooth Adapter"]
    end

    subgraph "3. Laptop Browser (Web App)"
        Laptop_HW -- "Web Bluetooth API" --> Dashboard["index.html (Dashboard)"]
        Dashboard -- "1. Decodes UTF-8 & Parses CSV" --> Parse["Data Parser"]
        Parse -- "2. Plot Data" --> Canvas["Canvas Charts"]
        Parse -- "3. Count Steps" --> Pedometer["Pedometer Algorithm"]
    end

    style IMU fill:#111928,stroke:#00f2fe,stroke-width:2px,color:#f3f4f6
    style TSENS fill:#111928,stroke:#ff5e3a,stroke-width:2px,color:#f3f4f6
    style Main fill:#111928,stroke:#9ca3af,stroke-width:2px,color:#f3f4f6
    style BLE_Host fill:#111928,stroke:#3bf876,stroke-width:2px,color:#f3f4f6
    style Laptop_HW fill:#111928,stroke:#00f2fe,stroke-width:2px,color:#f3f4f6
    style Dashboard fill:#111928,stroke:#9ca3af,stroke-width:2px,color:#f3f4f6
    style Canvas fill:#111928,stroke:#ff5e3a,stroke-width:2px,color:#f3f4f6
    style Pedometer fill:#111928,stroke:#3bf876,stroke-width:2px,color:#f3f4f6
```

### Detailed Flow Steps:

1. **Microcontroller Data Acquisition:**
   * **Accelerometer:** The ESP32-C6 queries the external **QMI8658 IMU** over the I2C bus (SDA on `GPIO18`, SCL on `GPIO19`) inside a dedicated FreeRTOS task ([sensor_stream_task](main/main.c#L375-L403)) running at **40 Hz** (every 25 ms).
   * **Temperature Sensor:** It queries the ESP32-C6's internal temperature sensor (TSENS) using ESP-IDF's temperature sensor driver.
   * **Serialization:** The data is serialized into a compact CSV text buffer: `"<temp>,<x>,<y>,<z>"` (e.g., `"27.50,-0.04,0.08,0.98"`).

2. **Microcontroller to Laptop (BLE Wireless Link):**
   * The firmware configures the **NimBLE BLE stack** to advertise as a peripheral under the local name `"ESP32-C6-BLE"`.
   * It registers a custom GATT Service (`0xFFE0`) and a stream Characteristic (`0xFFE1`) supporting both read operations and notifications.
   * To ensure high responsiveness, the ESP32-C6 negotiates a low-latency connection interval of **15ms - 30ms** upon client connection.
   * The firmware streams the CSV packet wirelessly via active BLE notification pushes ([ble_gatts_notify_custom](main/main.c#L393)), avoiding the overhead of client polling.

3. **Laptop to Web Dashboard (Browser Rendering):**
   * **Physical Reception:** The laptop's internal Bluetooth radio/adapter picks up the BLE advertising packets and handles the radio connection.
   * **Browser API:** The companion dashboard [index.html](main/index.html) uses the browser's native **Web Bluetooth API** (`navigator.bluetooth.requestDevice`) to connect to the custom BLE service.
   * **Data Processing:**
     * An event listener triggers on `characteristicvaluechanged` whenever a new notification is received on the laptop.
     * The incoming binary data is decoded using standard `TextDecoder('utf-8')` and split into its numeric parts: temperature, X, Y, and Z accelerations.
     * The parsed values are pushed to rolling arrays to render the live Canvas-based charts at **40 Hz** and run the client-side pedometer algorithm.

---

## 🔌 Hardware Wiring

Connect the **QMI8658 sensor** to the **ESP32-C6** development board as follows:

| QMI8658 Pin | ESP32-C6 Pin | Description |
| :--- | :--- | :--- |
| **VCC** | **3.3V** | Power Supply (3.3V Only!) |
| **GND** | **GND** | Ground |
| **SDA** | **GPIO18** | I2C Data Line (Internal pull-ups enabled) |
| **SCL** | **GPIO19** | I2C Clock Line (Internal pull-ups enabled) |

---

## 🛠️ Build & Flash Instructions

### Prerequisites
* ESP-IDF environment installed (v5.0 or later, tested on **v5.5.1**).
* An ESP32-C6 dev kit connected to the computer (e.g., on **COM3**).

### Compilation Commands
Open your ESP-IDF terminal in the project directory:

1. **Clean/Reconfigure (Optional):**
   ```bash
   Remove-Item -Path "sdkconfig" -ErrorAction SilentlyContinue
   ```
2. **Build the Project:**
   ```bash
   idf.py build
   ```
3. **Flash and Monitor:**
   ```bash
   idf.py -p COM3 flash monitor
   ```

*Press `Ctrl + ]` to exit the serial monitor.*

---

## 🌐 Running the Dashboard

1. Locate the file `main/index.html` inside the project.
2. Open `main/index.html` directly in a compatible web browser (**Google Chrome** or **Microsoft Edge** are recommended as they support Web Bluetooth).
3. Ensure Bluetooth is enabled on your host computer/laptop.
4. Click **"Conectare BLE"**, select **`ESP32-C6-BLE`** from the popup device list, and click **Pair**.
5. Once connected:
   * The overlay banner will dissolve.
   * Grids and scales will begin plotting.
   * Shake/tilt the sensor to see the X, Y, Z axes react.

---

## 🌐 Web Bluetooth Browser Compatibility

The companion dashboard uses the **Web Bluetooth API** to interact with the ESP32-C6 directly from the web browser. Because this is an experimental and security-sensitive API, browser support varies:

| Browser | Desktop Support | Mobile / Android Support | iOS / iPadOS Support | Notes |
| :--- | :---: | :---: | :---: | :--- |
| **Google Chrome** | Chrome 56+ (Windows, macOS, Linux, ChromeOS) | Chrome 56+ | ❌ Not Supported | Full native support. |
| **Microsoft Edge** | Edge 79+ (Windows, macOS) | Edge 79+ | ❌ Not Supported | Full native support. |
| **Opera** | Opera 43+ | Opera 43+ | ❌ Not Supported | Full native support. |
| **Samsung Internet** | — | Supported | ❌ Not Supported | Full native support on Android. |
| **Mozilla Firefox** | ❌ Not Supported | ❌ Not Supported | ❌ Not Supported | Declined to implement due to security concerns. |
| **Apple Safari** | ❌ Not Supported | ❌ Not Supported | ❌ Not Supported | Native WebKit does not expose Web Bluetooth. |
| **Bluefy / WebBLE** | — | — | Supported (iOS App) | Specialized iOS/iPadOS browsers that enable Web Bluetooth. |

> [!IMPORTANT]
> * **Secure Contexts Required:** The Web Bluetooth API is restricted to secure contexts. It will only work when accessed via `https://` or `http://localhost` (or direct file load in Chrome/Edge).
> * **Permissions:** Browsers require explicit user interaction (e.g., clicking a button like **"Conectare BLE"**) to show the Bluetooth device chooser popup.

---

## 🚶 Pedometer & Cadence Algorithm

The step counter is implemented in JavaScript on the client-side to allow high-speed processing without putting computation load on the microcontroller. 

### 1. Filtering & Magnitude Extraction
The raw `X`, `Y`, and `Z` acceleration vectors are combined to calculate the absolute magnitude:
$$A_{mag} = \sqrt{X^2 + Y^2 + Z^2}$$

To eliminate noise, an **Exponential Moving Average (EMA) low-pass filter** is applied:
$$A_{smoothed} = \alpha \cdot A_{mag} + (1 - \alpha) \cdot A_{smoothed}$$
*Currently tuned to $\alpha = 0.15$ (cutoff frequency $\approx 1.5\text{ Hz}$), which is optimal for human walking rhythms.*

### 2. Hysteresis Schmitt Trigger
To register a step and avoid jitter:
* **Step Triggered:** When $A_{smoothed}$ rises above **`1.18g`** (impact point).
* **Reset Trigger:** The state machine resets only when $A_{smoothed}$ falls back below **`1.05g`** (resting phase).

### 3. Double-Trigger Protection (Refractory Window)
A minimum time interval of **`350ms`** is enforced between consecutive steps. If a peak occurs sooner than 350ms, it is ignored (filtering out thigh tremors and small bounces).

### 4. Cadence Calculation
Step timestamps are stored in a rolling array. The cadence (steps per minute) is updated by counting steps in the last **10 seconds** and multiplying by `6`.
