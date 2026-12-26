<template>
  <div class="container">
    <!-- Header -->
    <div class="header">
      <h1>[PTZ DEBUG INTERFACE v1.0]</h1>
      
      <!-- Camera Selector -->
      <div class="camera-selector" v-if="wsStatus === 'connected'">
        <div class="camera-tabs">
          <button 
            v-for="n in (cameraStatus.cameras || 0)" 
            :key="n"
            @click="selectCamera(n - 1)"
            class="camera-tab"
            :class="{ active: cameraStatus.current === (n - 1) }"
          >
            CAM {{ n - 1 }}
          </button>
          <button 
            v-if="cameraStatus.cameras === 0 || !cameraStatus.cameras"
            class="camera-tab disabled"
          >
            NO CAMERAS
          </button>
        </div>
      </div>
      
      <div 
        class="status-badge" 
        :class="{
          'status-connected': wsStatus === 'connected',
          'status-disconnected': wsStatus === 'disconnected',
          'status-connecting': wsStatus === 'connecting'
        }"
      >
        [{{ wsStatus.toUpperCase() }}]
      </div>
    </div>

    <div class="content">
      <!-- Main Control Grid -->
      <div class="main-grid">
        <!-- Camera Stream -->
        <div class="section video-section">
          <div class="video-header">
            <h2 class="section-title">Camera Feed</h2>
            <div class="stream-controls">
              <div class="stream-port-input" v-if="!sameOrigin && !streamingStatus.streaming">
                <span class="port-label">Port:</span>
                <input 
                  type="number" 
                  v-model.number="streamPort" 
                  class="port-input"
                  min="1024"
                  max="65535"
                />
              </div>
              <select v-if="streamingStatus.sizes.length" :value="streamingStatus.size" @change="setSize" class="port-input size-input">
                <option v-for="size in streamingStatus.sizes" :key="size">{{ size }}</option>
              </select>
              <button 
                v-if="!streamingStatus.streaming"
                @click="startStreaming" 
                class="btn-success stream-btn"
              >
                [▶ START STREAM]
              </button>
              <button 
                v-else
                @click="stopStreaming" 
                class="btn-danger stream-btn"
              >
                [■ STOP STREAM]
              </button>
            </div>
          </div>
          <div class="stream-url" v-if="streamingStatus.streaming && streamingStatus.url">
            <span class="url-label">Stream URL:</span>
            <code class="url-value">{{ streamingStatus.url }}</code>
            <button @click="copyStreamUrl" class="copy-btn" title="Copy URL">📋</button>
          </div>
          <div class="video-placeholder">
            <!-- Video Stream -->
            <img 
              v-if="streamingStatus.streaming && streamingStatus.url"
              :src="streamingStatus.url"
              class="video-stream"
              alt="Camera Stream"
              @error="handleStreamError"
            />
            
            <!-- Overlay when not streaming -->
            <div class="video-overlay" v-if="!streamingStatus.streaming">
              <div class="crosshair"></div>
              <div class="video-grid"></div>
            </div>
            
            <!-- Video Info Overlay -->
            <div class="video-info">
              <div class="video-status">
                <span class="status-indicator" :class="streamingStatus.streaming ? 'active' : ''"></span>
                <span>{{ streamingStatus.streaming ? 'STREAMING' : 'NO SIGNAL' }}</span>
              </div>
              <div class="video-details">
                <span>CAM {{ cameraStatus.current !== undefined ? cameraStatus.current : '-' }}</span>
                <span>ZOOM: {{ zoomLevel || '-' }}</span>
              </div>
            </div>
            
            <!-- No Signal Message -->
            <div class="no-signal" v-if="!streamingStatus.streaming">
              <div class="signal-icon">📹</div>
              <div>AWAITING VIDEO STREAM</div>
              <div style="font-size: 0.7rem; opacity: 0.5; margin-top: 5px;">
                Click START STREAM to begin
              </div>
            </div>
          </div>
        </div>

        <!-- PTZ Controls Section -->
        <div class="controls-panel">
          <!-- PTZ Controls -->
          <div class="section">
            <h2 class="section-title">PTZ Controls</h2>
            
            <!-- Pan/Tilt Grid -->
            <div class="ptz-grid">
              <!-- Top Row -->
              <div></div>
              <button 
                @mousedown="startTilt(1)" 
                @mouseup="stopMovement" 
                @mouseleave="stopMovement"
                @touchstart.prevent="startTilt(1)" 
                @touchend.prevent="stopMovement" @touchcancel="stopMovement"
                class="ptz-btn"
              >
                ▲
              </button>
              <div></div>

              <!-- Middle Row -->
              <button 
                @mousedown="startPan(-1)" 
                @mouseup="stopMovement" 
                @mouseleave="stopMovement"
                @touchstart.prevent="startPan(-1)" 
                @touchend.prevent="stopMovement" @touchcancel="stopMovement"
                class="ptz-btn"
              >
                ◄
              </button>
              <button @click="goHome" class="ptz-btn center">
                ◉
              </button>
              <button 
                @mousedown="startPan(1)" 
                @mouseup="stopMovement" 
                @mouseleave="stopMovement"
                @touchstart.prevent="startPan(1)" 
                @touchend.prevent="stopMovement" @touchcancel="stopMovement"
                class="ptz-btn"
              >
                ►
              </button>

              <!-- Bottom Row -->
              <div></div>
              <button 
                @mousedown="startTilt(-1)" 
                @mouseup="stopMovement" 
                @mouseleave="stopMovement"
                @touchstart.prevent="startTilt(-1)" 
                @touchend.prevent="stopMovement" @touchcancel="stopMovement"
                class="ptz-btn"
              >
                ▼
              </button>
              <div></div>
            </div>

            <!-- Zoom Controls -->
            <div class="zoom-controls">
              <button @click="zoomOut" class="btn-primary">
                [-] Zoom Out
              </button>
              <button @click="stopMovement" class="btn-danger">
                [X] Stop All
              </button>
              <button @click="zoomIn" class="btn-primary">
                [+] Zoom In
              </button>
            </div>
            <input v-if="sameOrigin" type="range" min="100" max="1000" step="10"
              :value="zoomLevel || 100" @input="setZoom" class="slider" aria-label="Zoom" />
          </div>

          <!-- Presets -->
          <div class="section">
            <h2 class="section-title">Presets</h2>
            <div class="input-group" style="margin-bottom: 10px;">
              <button 
                @click="saveMode = !saveMode" 
                :class="saveMode ? 'btn-danger' : 'btn-secondary'"
                style="width: 100%;"
              >
                {{ saveMode ? '[SAVE MODE: ON]' : '[RECALL MODE]' }}
              </button>
            </div>
            <div class="preset-grid">
              <button 
                v-for="n in 8" 
                :key="n"
                @click="handlePreset(n - 1)"
                :class="saveMode ? 'preset-btn save-mode' : 'preset-btn'"
              >
                {{ saveMode ? 'SAVE' : 'LOAD' }} #{{ n - 1 }}
              </button>
            </div>
          </div>

          <!-- Image settings, as reported by the camera -->
          <details class="section" v-if="controls.length">
            <summary class="section-title">Image</summary>
            <label v-for="c in controls" :key="c.id" class="control-row" :class="{ inactive: c.inactive }">
              <span>{{ c.name }}</span>
              <input v-if="c.type === 'bool'" type="checkbox" :checked="!!c.value"
                @change="setControl(c, $event.target.checked ? 1 : 0)" />
              <select v-else-if="c.type === 'menu'" :value="c.value" class="port-input size-input"
                @change="setControl(c, $event.target.value)">
                <option v-for="o in c.options" :key="o.value" :value="o.value">{{ o.label }}</option>
              </select>
              <input v-else type="range" class="slider" :min="c.min" :max="c.max" :step="c.step"
                :value="c.value" :disabled="c.inactive" @change="setControl(c, $event.target.value)" />
            </label>
          </details>
        </div>
      </div>
    </div>
  </div>
</template>

<script setup>
import { ref, onMounted, onUnmounted } from 'vue'

// State
// Served by the Linux daemon: same origin. Vite dev server: local PTZControlWS.
const sameOrigin = import.meta.env.PROD
const wsUrl = ref(sameOrigin
  ? `${location.protocol === 'https:' ? 'wss' : 'ws'}://${location.host}/ws`
  : 'ws://localhost:8765')
const controls = ref([])
let reconnectTimer = null
let zoomTimer = null
const wsStatus = ref('disconnected')
const ws = ref(null)
const cameraStatus = ref({})
const zoomLevel = ref(null)
const saveMode = ref(false)
const streamingStatus = ref({ streaming: false, url: '', size: '', sizes: [] })
const streamPort = ref(8080)

// WebSocket Functions
function connect() {
  if (ws.value) return
  
  wsStatus.value = 'connecting'
  console.log('[WS] Connecting to', wsUrl.value)
  
  ws.value = new WebSocket(wsUrl.value)
  
  ws.value.onopen = () => {
    wsStatus.value = 'connected'
    console.log('[WS] Connection established')
    
    // Just get status - don't auto-connect if cameras are already connected
    setTimeout(() => {
      sendCommand('status')
      sendCommand('stream_status')
      sendCommand('zoom_level')
      if (sameOrigin) sendCommand('controls')
    }, 300)
  }
  
  ws.value.onclose = () => {
    wsStatus.value = 'disconnected'
    console.error('[WS] Connection terminated')
    ws.value = null
    reconnectTimer = setTimeout(connect, 3000)
  }
  
  ws.value.onerror = (error) => {
    console.error('[ERROR] WebSocket failure', error)
  }
  
  ws.value.onmessage = (event) => {
    try {
      const response = JSON.parse(event.data)
      handleResponse(response)
    } catch (e) {
      console.error('[ERROR] Failed to parse response:', e.message)
    }
  }
}

function disconnect() {
  clearTimeout(reconnectTimer)
  if (ws.value) {
    ws.value.onclose = null
    ws.value.close()
    ws.value = null
  }
  wsStatus.value = 'disconnected'
}

function sendCommand(command, params = {}) {
  if (!ws.value || wsStatus.value !== 'connected') {
    console.error('[ERROR] No active connection')
    return
  }
  
  const message = { command, params }
  ws.value.send(JSON.stringify(message))
  console.log('[TX] CMD:', command, params)
}

function handleResponse(response) {
  if (response.success) {
    console.log('[RX]', response.message || 'OK', response.data)
    
    // Update state based on response
    if (response.data) {
      // Handle camera status (number of connected cameras)
      if (response.data.cameras !== undefined && typeof response.data.cameras === 'number') {
        cameraStatus.value = {
          cameras: response.data.cameras,
          current: response.data.current
        }
        console.log('[DATA] Connected cameras:', response.data.cameras, 'Active:', response.data.current)
      }
      
      if (response.data.zoom !== undefined) {
        zoomLevel.value = response.data.zoom
        console.log('[DATA] Zoom level:', response.data.zoom)
      }
      
      if (response.data.controls) controls.value = response.data.controls

      // Handle streaming status
      if (response.data.streaming !== undefined) {
        streamingStatus.value = {
          streaming: response.data.streaming,
          url: response.data.url || '',
          size: response.data.size || '',
          sizes: response.data.sizes || []
        }
        console.log('[DATA] Streaming:', response.data.streaming, 'URL:', response.data.url)
      }
    }
  } else {
    console.error('[ERROR]', response.message || 'Command failed')
  }
}

// Camera Management
function selectCamera(index) {
  sendCommand('select', { index })
  console.log('[SYSTEM] Selected camera:', index)
}

// Streaming Controls
function startStreaming() {
  sendCommand('stream_start', { port: streamPort.value })
  console.log('[STREAM] Starting MJPEG stream on port', streamPort.value)
}

function stopStreaming() {
  sendCommand('stream_stop')
  console.log('[STREAM] Stopping stream...')
}

function getStreamStatus() {
  sendCommand('stream_status')
}

function handleStreamError() {
  console.error('[STREAM] Failed to load video stream')
}

function copyStreamUrl() {
  if (streamingStatus.value.url) {
    navigator.clipboard.writeText(streamingStatus.value.url)
    console.log('[STREAM] URL copied to clipboard')
  }
}

// PTZ Controls
function startPan(direction) {
  sendCommand('pan', { direction, continuous: true })
}

function startTilt(direction) {
  sendCommand('tilt', { direction, continuous: true })
}

function stopMovement() {
  sendCommand('stop')
}

function zoomIn() {
  sendCommand('zoom', { direction: 1 })
  setTimeout(() => {
    sendCommand('zoom_level')
  }, 100)
}

function zoomOut() {
  sendCommand('zoom', { direction: -1 })
  setTimeout(() => {
    sendCommand('zoom_level')
  }, 100)
}

// The camera accepts absolute zoom; the slider is throttled to 10 commands/s
function setZoom(event) {
  zoomLevel.value = Number(event.target.value)
  if (zoomTimer) return
  zoomTimer = setTimeout(() => {
    zoomTimer = null
    sendCommand('zoom', { level: zoomLevel.value })
  }, 100)
}

function setControl(control, value) {
  sendCommand('control', { id: control.id, value: Number(value) })
}

function setSize(event) {
  sendCommand('stream_start', { size: event.target.value })
}

function goHome() {
  sendCommand('home')
}

// Presets
function handlePreset(number) {
  if (saveMode.value) {
    sendCommand('preset', { number, save: true })
  } else {
    sendCommand('preset', { number })
  }
}

// Lifecycle
onMounted(() => {
  console.log('[SYSTEM] PTZ Control UI v1.0 initialized')
  
  // Auto-connect to WebSocket
  setTimeout(() => {
    console.log('[SYSTEM] Auto-connecting to WebSocket...')
    connect()
  }, 500)
})

onUnmounted(() => {
  disconnect()
})
</script>

