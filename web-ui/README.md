# PTZ Camera Control - Web UI

Vue 3 Composition API interface for controlling PTZ cameras via WebSocket.

## Features

- Real-time WebSocket connection
- Camera discovery and connection
- Pan/Tilt controls (mouse/touch)
- Zoom in/out
- 8 preset positions (save/recall)
- Home position
- Activity logging
- Responsive design

## Setup

```bash
# Install dependencies
npm install

# Start development server
npm run dev

# Build for production
npm run build
```

## Usage

1. Start the PTZ Control WebSocket server (`PTZControlWS.exe`)
2. Open the web UI (default: http://localhost:3000)
3. Connect to WebSocket (default: ws://localhost:8765)
4. List and connect to cameras
5. Control your PTZ camera!

## Controls

- **Pan/Tilt**: Click and hold arrow buttons
- **Zoom**: Click +/- buttons
- **Home**: Center button in control pad
- **Presets**: Toggle Save Mode, then click preset buttons
- **Stop**: Red stop button stops all movement



