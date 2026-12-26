#!/usr/bin/env python3
"""ptzd - Logitech PTZ cameras on Linux: motors, zoom, presets, image settings, video.

Same JSON/WebSocket protocol as PTZControlWS.exe, plus the web UI and the MJPEG
stream, all on a single port. Uses the stock uvcvideo driver; home and presets go
through the Logitech extension unit.
"""
import argparse
import asyncio
import ctypes
import errno
import fcntl
import glob
import hmac
import json
import logging
import os
import struct
from pathlib import Path

from aiohttp import WSMsgType, web

log = logging.getLogger("ptzd")

SUPPORTED = {("046d", "085f"): "PTZ Pro 2"}

VIDIOC_G_CTRL = 0xC008561B
VIDIOC_S_CTRL = 0xC008561C
VIDIOC_QUERYCTRL = 0xC0445624
VIDIOC_QUERYMENU = 0xC02C5625
NEXT_CTRL = 0x80000000
FLAG_DISABLED, FLAG_INACTIVE = 0x1, 0x10
TYPES = {1: "int", 2: "bool", 3: "menu"}

CID_POWER_LINE = 0x00980918
CID_ZOOM = 0x009A090D
CID_PAN_SPEED = 0x009A0920
CID_TILT_SPEED = 0x009A0921
MOTION_CIDS = {CID_ZOOM, CID_PAN_SPEED, CID_TILT_SPEED}

# Logitech peripheral-control XU {ffe52d21-8030-4e2c-82d9-f587d00540bd}
XU_PERIPHERAL_GUID = bytes.fromhex("212de5ff30802c4e82d9f587d00540bd")
XU_PANTILT_MODE = 2
MODE_HOME, MODE_SAVE, MODE_RECALL = 3, 4, 12
NUM_PRESETS = 8

# A held button must never leave a motor running if its "stop" gets lost.
MAX_MOVE_SECONDS = 10
SIZES = ["640x360", "1280x720", "1920x1080"]


class XuQuery(ctypes.Structure):
    _fields_ = [("unit", ctypes.c_uint8), ("selector", ctypes.c_uint8),
                ("query", ctypes.c_uint8), ("size", ctypes.c_uint16),
                ("data", ctypes.c_void_p)]


UVCIOC_CTRL_QUERY = (3 << 30) | (ctypes.sizeof(XuQuery) << 16) | (ord("u") << 8) | 0x21
UVC_SET_CUR = 0x01


def sign(value):
    return (value > 0) - (value < 0)


def find_device():
    """Return (devnode, name, xu_unit) of the first supported camera, or None."""
    for entry in sorted(glob.glob("/sys/class/video4linux/video*")):
        usb = Path(entry, "device").resolve().parent
        try:
            ids = tuple((usb / f).read_text().strip() for f in ("idVendor", "idProduct"))
            if ids not in SUPPORTED or Path(entry, "index").read_text().strip() != "0":
                continue
            descriptors = (usb / "descriptors").read_bytes()
        except OSError:
            continue
        # Extension unit descriptor: len, 0x24, 0x06, unitID, GUID...
        at = descriptors.find(XU_PERIPHERAL_GUID)
        unit = descriptors[at - 1] if at > 3 and descriptors[at - 3:at - 1] == b"\x24\x06" else None
        return "/dev/" + os.path.basename(entry), SUPPORTED[ids], unit
    return None


class Camera:
    """Blocking V4L2 access. Opened lazily, reopened after an unplug."""

    def __init__(self):
        self.fd = None
        self.path = self.name = self.unit = None

    def open(self):
        if self.fd is not None:
            # The node may be gone (unplugged) or belong to a new enumeration.
            found = find_device()
            if found and found[0] == self.path:
                return
            self.close()
        found = find_device()
        if not found:
            raise OSError(errno.ENODEV, "camera not found")
        self.path, self.name, self.unit = found
        self.fd = os.open(self.path, os.O_RDWR | os.O_NONBLOCK)
        log.info("camera %s on %s (extension unit %s)", self.name, self.path, self.unit)
        try:
            self.set(CID_POWER_LINE, 1)  # 50 Hz mains
        except OSError as e:
            log.warning("50 Hz setting refused: %s", e)

    def close(self):
        if self.fd is not None:
            os.close(self.fd)
            self.fd = None

    def ioctl(self, request, buf):
        self.open()
        try:
            return fcntl.ioctl(self.fd, request, buf)
        except OSError as e:
            if e.errno in (errno.ENODEV, errno.EBADF, errno.ESHUTDOWN):
                self.close()
            raise

    def get(self, cid):
        return struct.unpack("Ii", self.ioctl(VIDIOC_G_CTRL, struct.pack("Ii", cid, 0)))[1]

    def set(self, cid, value):
        self.ioctl(VIDIOC_S_CTRL, struct.pack("Ii", cid, value))

    def query(self, cid):
        raw = self.ioctl(VIDIOC_QUERYCTRL, struct.pack("II32s4iI8x", cid, 0, b"", 0, 0, 0, 0, 0))
        cid, kind, name, lo, hi, step, default, flags = struct.unpack("II32s4iI8x", raw)
        return {"id": cid, "type": TYPES.get(kind), "name": name.split(b"\0")[0].decode(),
                "min": lo, "max": hi, "step": step, "default": default, "flags": flags}

    def controls(self):
        """Image settings (motors and zoom have their own commands)."""
        out, cid = [], 0
        while True:
            try:
                c = self.query(cid | NEXT_CTRL)
            except OSError as e:
                if e.errno == errno.EINVAL:
                    return out
                raise
            cid = c["id"]
            flags = c.pop("flags")
            if not c["type"] or flags & FLAG_DISABLED or cid in MOTION_CIDS:
                continue
            c["inactive"] = bool(flags & FLAG_INACTIVE)
            c["value"] = self.get(cid)
            if c["type"] == "menu":
                c["options"] = self.menu(c)
            out.append(c)

    def menu(self, c):
        options = []
        for i in range(c["min"], c["max"] + 1):
            try:
                raw = self.ioctl(VIDIOC_QUERYMENU, struct.pack("II32s4x", c["id"], i, b""))
            except OSError as e:
                if e.errno != errno.EINVAL:
                    raise
                continue
            options.append({"value": i, "label": raw[8:40].split(b"\0")[0].decode()})
        return options

    def set_control(self, cid, value):
        c = self.query(cid)
        if not c["type"] or cid in MOTION_CIDS:
            raise ValueError("not an image setting")
        self.set(cid, max(c["min"], min(c["max"], value)))

    def zoom_to(self, level):
        c = self.query(CID_ZOOM)
        level = max(c["min"], min(c["max"], level))
        self.set(CID_ZOOM, level)
        return level

    def mode(self, value):
        self.open()
        if self.unit is None:
            raise OSError(errno.ENOTSUP, "no Logitech extension unit")
        data = ctypes.create_string_buffer(bytes([value]), 1)
        self.ioctl(UVCIOC_CTRL_QUERY,
                   XuQuery(self.unit, XU_PANTILT_MODE, UVC_SET_CUR, 1, ctypes.addressof(data)))


class Streamer:
    """One ffmpeg (no transcoding) shared by all viewers; none when nobody watches."""

    def __init__(self, size):
        self.size = size
        self.enabled = True
        self.clients = set()
        self.task = None
        self.proc = None

    def subscribe(self):
        queue = asyncio.Queue(maxsize=2)
        self.clients.add(queue)
        if self.task is None or self.task.done():
            self.task = asyncio.create_task(self.run())
        return queue

    def unsubscribe(self, queue):
        self.clients.discard(queue)

    def restart(self):
        if self.proc and self.proc.returncode is None:
            self.proc.terminate()

    def stop(self):
        self.enabled = False
        for queue in list(self.clients):
            self.push(queue, None)
        self.clients.clear()
        self.restart()

    @staticmethod
    def push(queue, frame):
        # A slow viewer skips frames instead of falling behind.
        if queue.full():
            queue.get_nowait()
        queue.put_nowait(frame)

    async def run(self):
        while self.clients:
            try:
                await self.capture()
            except (OSError, asyncio.IncompleteReadError, asyncio.TimeoutError, ValueError) as e:
                log.warning("video interrupted: %s", e or type(e).__name__)
            if self.clients:
                await asyncio.sleep(1)

    async def capture(self):
        found = await asyncio.to_thread(find_device)
        if not found:
            raise OSError(errno.ENODEV, "camera not found")
        self.proc = proc = await asyncio.create_subprocess_exec(
            "ffmpeg", "-hide_banner", "-loglevel", "error", "-nostdin",
            "-f", "v4l2", "-input_format", "mjpeg", "-video_size", self.size,
            "-framerate", "30", "-i", found[0], "-c", "copy", "-f", "mpjpeg", "-flush_packets", "1", "-",
            stdout=asyncio.subprocess.PIPE, limit=8 << 20)
        try:
            while self.clients:
                header = await asyncio.wait_for(proc.stdout.readuntil(b"\r\n\r\n"), 8)
                length = int(header.lower().split(b"content-length:")[1].split(b"\r\n")[0])
                frame = await asyncio.wait_for(proc.stdout.readexactly(length), 8)
                for queue in list(self.clients):
                    self.push(queue, frame)
        except IndexError:
            raise ValueError("unexpected ffmpeg output")
        finally:
            if proc.returncode is None:
                proc.kill()
            await proc.wait()


class Server:
    def __init__(self, token, ui, size):
        self.camera = Camera()
        self.lock = asyncio.Lock()
        self.streamer = Streamer(size)
        self.token = token
        self.ui = ui
        self.motor_ms = 70
        self.deadline = None
        self.mover = None

    async def call(self, fn, *args):
        async with self.lock:
            return await asyncio.to_thread(fn, *args)

    async def move(self, cid, direction, continuous, owner):
        direction = sign(direction)
        if self.deadline:
            self.deadline.cancel()
            self.deadline = None
        await self.call(self.camera.set, cid, direction)
        if not direction:
            return
        if continuous:
            self.mover = owner
            self.deadline = asyncio.get_running_loop().call_later(
                MAX_MOVE_SECONDS, lambda: asyncio.ensure_future(self.halt()))
        else:
            await asyncio.sleep(self.motor_ms / 1000)
            await self.call(self.camera.set, cid, 0)

    async def halt(self):
        if self.deadline:
            self.deadline.cancel()
        self.deadline = self.mover = None
        await self.call(self.camera.set, CID_PAN_SPEED, 0)
        await self.call(self.camera.set, CID_TILT_SPEED, 0)

    def stream_state(self, request):
        on = self.streamer.enabled
        return {"streaming": on, "size": self.streamer.size, "sizes": SIZES,
                "url": f"{request.scheme}://{request.host}/stream.mjpeg" if on else ""}

    async def command(self, name, p, owner, request):
        cam = self.camera
        if name in ("status", "connect", "list"):
            try:
                await self.call(cam.open)
                present = 1
            except OSError:
                present = 0
            if name == "list":
                cams = [{"name": cam.name, "path": cam.path}] if present else []
                return "", {"cameras": cams, "connected": present, "current": 0}
            if name == "connect" and not present:
                raise OSError(errno.ENODEV, "camera not found")
            return "", {"cameras": present, "current": 0}
        if name in ("select", "disconnect"):
            return "Single camera, always connected", {"current": 0}
        if name in ("pan", "tilt"):
            cid = CID_PAN_SPEED if name == "pan" else CID_TILT_SPEED
            await self.move(cid, int(p.get("direction", 0)), bool(p.get("continuous")), owner)
            return name, None
        if name == "stop":
            await self.halt()
            return "Stopped movement", None
        if name == "zoom":
            if "level" in p:
                level = int(p["level"])
            else:
                level = await self.call(cam.get, CID_ZOOM) + 45 * sign(int(p.get("direction", 0)))
            return "Zoom", {"zoom": await self.call(cam.zoom_to, level)}
        if name == "zoom_level":
            return "", {"zoom": await self.call(cam.get, CID_ZOOM)}
        if name == "home":
            await self.call(cam.mode, MODE_HOME)
            return "Moving to home position", {"zoom": await self.call(cam.zoom_to, 100)}
        if name == "preset":
            number = int(p.get("number", 0))
            if not 0 <= number < NUM_PRESETS:
                raise ValueError("Invalid preset number (0-7)")
            save = bool(p.get("save"))
            await self.call(cam.mode, (MODE_SAVE if save else MODE_RECALL) + number)
            return f"{'Saved' if save else 'Recalled'} preset {number}", None
        if name == "controls":
            return "", {"controls": await self.call(cam.controls)}
        if name == "control":
            await self.call(cam.set_control, int(p["id"]), int(p["value"]))
            return "", {"controls": await self.call(cam.controls)}
        if name == "settings":
            if "motor_interval" in p:
                self.motor_ms = max(10, min(1000, int(p["motor_interval"])))
            return "", {"logitech_motion": False, "motor_interval": self.motor_ms}
        if name == "stream_start":
            size = p.get("size", self.streamer.size)
            if size not in SIZES:
                raise ValueError("Unsupported size")
            self.streamer.enabled = True
            if size != self.streamer.size:
                self.streamer.size = size
                self.streamer.restart()
            return "", self.stream_state(request)
        if name == "stream_stop":
            self.streamer.stop()
            return "", self.stream_state(request)
        if name == "stream_status":
            return "", self.stream_state(request)
        raise ValueError(f"Unknown command: {name}")

    async def ws(self, request):
        origin = request.headers.get("Origin")
        if origin and origin.split("://")[-1] != request.host:
            raise web.HTTPForbidden(text="cross-origin")
        ws = web.WebSocketResponse(heartbeat=5)
        await ws.prepare(request)
        try:
            async for msg in ws:
                if msg.type != WSMsgType.TEXT:
                    continue
                try:
                    req = json.loads(msg.data)
                    text, data = await self.command(req["command"], req.get("params") or {}, ws, request)
                    reply = {"success": True, "message": text}
                    if data is not None:
                        reply["data"] = data
                except (OSError, ValueError, KeyError, TypeError, AttributeError) as e:
                    reply = {"success": False, "message": str(e)}
                await ws.send_json(reply)
        finally:
            if self.mover is ws:
                try:
                    await self.halt()
                except OSError:
                    pass
        return ws

    async def stream(self, request):
        if not self.streamer.enabled:
            raise web.HTTPServiceUnavailable(text="stream stopped")
        resp = web.StreamResponse(headers={
            "Content-Type": "multipart/x-mixed-replace; boundary=frame", "Cache-Control": "no-store"})
        await resp.prepare(request)
        queue = self.streamer.subscribe()
        try:
            while (frame := await queue.get()) is not None:
                await resp.write(b"--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %d\r\n\r\n"
                                 % len(frame) + frame + b"\r\n")
        except ConnectionResetError:
            pass
        finally:
            self.streamer.unsubscribe(queue)
        return resp

    async def snapshot(self, request):
        if not self.streamer.enabled:
            raise web.HTTPServiceUnavailable(text="stream stopped")
        queue = self.streamer.subscribe()
        try:
            # The first frames come out before auto-exposure has settled.
            for _ in range(10):
                frame = await asyncio.wait_for(queue.get(), 10)
        except asyncio.TimeoutError:
            raise web.HTTPServiceUnavailable(text="no image from camera")
        finally:
            self.streamer.unsubscribe(queue)
        if frame is None:
            raise web.HTTPServiceUnavailable(text="stream stopped")
        return web.Response(body=frame, content_type="image/jpeg", headers={"Cache-Control": "no-store"})

    @web.middleware
    async def auth(self, request, handler):
        def ok(value):
            return hmac.compare_digest(value.encode(), self.token.encode())
        if ok(request.query.get("k", "")):
            if request.path != "/":
                return await handler(request)
            resp = web.HTTPFound("/")
            resp.set_cookie("ptz", self.token, max_age=31536000, httponly=True, samesite="Strict")
            return resp
        if ok(request.cookies.get("ptz", "")):
            return await handler(request)
        return web.Response(status=401, text="Access key required: open /?k=<key>")

    async def index(self, request):
        return web.FileResponse(self.ui / "index.html", headers={"Cache-Control": "no-cache"})

    async def shutdown(self, app):
        self.streamer.stop()
        if self.mover:
            try:
                await self.halt()
            except OSError:
                pass

    def app(self):
        app = web.Application(middlewares=[self.auth])
        app.add_routes([web.get("/", self.index), web.get("/ws", self.ws),
                        web.get("/stream.mjpeg", self.stream), web.get("/snapshot.jpg", self.snapshot),
                        web.static("/assets", self.ui / "assets")])
        app.on_shutdown.append(self.shutdown)
        return app


def main():
    ap = argparse.ArgumentParser(description="Logitech PTZ camera server for Linux")
    ap.add_argument("--host", default="0.0.0.0")
    ap.add_argument("-p", "--port", type=int, default=8765)
    ap.add_argument("--ui", type=Path, default=Path(__file__).parent / "ui", help="built web-ui")
    ap.add_argument("--size", choices=SIZES, default="1280x720")
    args = ap.parse_args()
    logging.basicConfig(level=logging.INFO, format="%(levelname)s %(message)s")
    token = os.environ.get("PTZ_TOKEN", "")
    if len(token) < 16:
        ap.error("PTZ_TOKEN must be set (16 characters or more)")
    # No access log: URLs may carry the key.
    web.run_app(Server(token, args.ui, args.size).app(), host=args.host, port=args.port,
                access_log=None, shutdown_timeout=3)


if __name__ == "__main__":
    main()
