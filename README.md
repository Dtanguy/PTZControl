# PTZControlWS

WebSocket-based PTZ Camera Controller for Logitech cameras.

## Overview

Headless console application that controls Logitech PTZ cameras via WebSocket. No GUI - control your cameras from any WebSocket client (web app, Node.js, Python, etc.).

### Supported Cameras
- Logitech PTZ Pro / PTZ Pro 2
- Logitech Rally
- Logitech Group Camera
- ConferenceCam CC3000e

## Building

Requires Visual Studio 2022 with C++ Desktop Development workload.

```powershell
MSBuild PTZControlWS\PTZControlWS.sln /p:Configuration=Release /p:Platform=x64
```

Output: `PTZControlWS\x64\Release\PTZControlWS.exe`

## Usage

```
PTZControlWS.exe [options]

Options:
  -p, --port <port>      WebSocket port (default: 8765)
  -n, --no-auto-connect  Don't auto-connect to cameras on startup
  -h, --help             Show help
```

## WebSocket API

Connect to `ws://localhost:8765` and send JSON commands:

### Camera Management

```json
// List all video devices
{"command": "list"}

// Auto-connect to supported PTZ cameras
{"command": "connect"}

// Connect to specific camera by index
{"command": "connect", "params": {"index": 0}}

// Connect by name filter
{"command": "connect", "params": {"name": "PTZ"}}

// Disconnect all cameras
{"command": "disconnect"}

// Select active camera (when multiple connected)
{"command": "select", "params": {"index": 0}}

// Get current status
{"command": "status"}
```

### PTZ Controls

```json
// Pan: 1 = right, -1 = left, 0 = stop
{"command": "pan", "params": {"direction": 1}}

// Continuous pan (holds until stop)
{"command": "pan", "params": {"direction": 1, "continuous": true}}

// Tilt: 1 = up, -1 = down, 0 = stop
{"command": "tilt", "params": {"direction": 1}}

// Zoom: 1 = in, -1 = out
{"command": "zoom", "params": {"direction": 1}}

// Get current zoom level
{"command": "zoom_level"}

// Go to home position
{"command": "home"}

// Stop all movement
{"command": "stop"}
```

### Presets

```json
// Recall preset (0-7)
{"command": "preset", "params": {"number": 0}}

// Save current position to preset
{"command": "preset", "params": {"number": 0, "save": true}}
```

### Settings

```json
// Get/set camera settings
{"command": "settings", "params": {
  "logitech_motion": true,    // Use Logitech motion control
  "motor_interval": 70        // Motor interval timer (ms)
}}
```

### Streaming

```json
// Start MJPEG stream (default port 8080)
{"command": "stream_start"}

// Start stream on custom port
{"command": "stream_start", "params": {"port": 8081}}

// Stop stream
{"command": "stream_stop"}

// Get stream status
{"command": "stream_status"}
```

The MJPEG stream is accessible at `http://localhost:8080/stream.mjpeg` (or your custom port).

## Response Format

All commands return JSON:

```json
{
  "success": true,
  "message": "Optional status message",
  "data": { /* Optional response data */ }
}
```

## Example: Browser Console

```javascript
const ws = new WebSocket('ws://localhost:8765');
ws.onmessage = (e) => console.log(JSON.parse(e.data));
ws.onopen = () => {
  // List cameras
  ws.send(JSON.stringify({command: 'list'}));
  
  // Pan right
  ws.send(JSON.stringify({command: 'pan', params: {direction: 1}}));
};
```

## Example: Python

```python
import asyncio
import websockets
import json

async def control_camera():
    async with websockets.connect('ws://localhost:8765') as ws:
        # List cameras
        await ws.send(json.dumps({'command': 'list'}))
        print(await ws.recv())
        
        # Go home
        await ws.send(json.dumps({'command': 'home'}))
        print(await ws.recv())

asyncio.run(control_camera())
```

## License

MIT License - See LICENSE file

