import asyncio
import json
import subprocess
import threading
from pathlib import Path
from typing import Literal

from fastapi import FastAPI, HTTPException, WebSocket, WebSocketDisconnect
from fastapi.middleware.cors import CORSMiddleware
from fastapi.responses import FileResponse
from pydantic import BaseModel, Field

BASE_DIR = Path(__file__).resolve().parent
EXE_PATH = BASE_DIR / "zdd_backend.exe"
HTML_PATH = BASE_DIR / "static" / "index.html"


class CppEngineBridge:
    """Thread-safe stdin/stdout bridge to the compiled C++17 Zero-Day Defense engine."""

    def __init__(self, exe_path: Path) -> None:
        self.exe_path = exe_path
        self._lock = threading.Lock()
        self._proc: subprocess.Popen[str] | None = None
        self._start()

    def _start(self) -> None:
        if not self.exe_path.exists():
            raise FileNotFoundError(f"Missing C++ backend binary: {self.exe_path}")
        self._proc = subprocess.Popen(
            [str(self.exe_path)],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            bufsize=1,
        )

    def send(self, command: str) -> dict:
        with self._lock:
            if self._proc is None or self._proc.poll() is not None:
                self._start()
            assert self._proc is not None and self._proc.stdin and self._proc.stdout

            self._proc.stdin.write(command.strip() + "\n")
            self._proc.stdin.flush()

            raw_line = self._proc.stdout.readline()
            if not raw_line:
                err = self._proc.stderr.read() if self._proc.stderr else ""
                raise RuntimeError(f"C++ backend exited unexpectedly: {err}")
            return json.loads(raw_line)

    def close(self) -> None:
        with self._lock:
            if self._proc and self._proc.poll() is None:
                try:
                    self._proc.stdin.write("QUIT\n")
                    self._proc.stdin.flush()
                    self._proc.wait(timeout=2)
                except Exception:
                    self._proc.kill()


class DeployRequest(BaseModel):
    row: int = Field(..., ge=0, le=4)
    col: int = Field(..., ge=0, le=8)
    hero_id: Literal["miner", "turret", "firewall", "cryo", "emp"]


class TileRequest(BaseModel):
    row: int = Field(..., ge=0, le=4)
    col: int = Field(..., ge=0, le=8)


class TickRequest(BaseModel):
    dt: float = Field(0.05, gt=0.0, le=0.25)


app = FastAPI(title="Zero-Day Defense C++ Backend API", version="1.0.0")
app.add_middleware(
    CORSMiddleware,
    allow_origins=["*"],
    allow_methods=["*"],
    allow_headers=["*"],
)

bridge = CppEngineBridge(EXE_PATH)


@app.on_event("shutdown")
def on_shutdown() -> None:
    bridge.close()


@app.get("/")
def serve_ui():
    if HTML_PATH.exists():
        return FileResponse(HTML_PATH)
    return {"status": "ok", "message": "Place index.html at static/index.html or call /api/state"}


@app.get("/api/state")
def get_state():
    try:
        # Advance by a tiny epsilon or return current tick snapshot
        return bridge.send("TICK 0.001")
    except Exception as exc:
        raise HTTPException(status_code=500, detail=str(exc))


@app.post("/api/tick")
def tick_engine(req: TickRequest):
    try:
        return bridge.send(f"TICK {req.dt:.4f}")
    except Exception as exc:
        raise HTTPException(status_code=500, detail=str(exc))


@app.post("/api/deploy")
def deploy_hero(req: DeployRequest):
    try:
        return bridge.send(f"DEPLOY {req.row} {req.col} {req.hero_id}")
    except Exception as exc:
        raise HTTPException(status_code=500, detail=str(exc))


@app.post("/api/salvage")
def salvage_hero(req: TileRequest):
    try:
        return bridge.send(f"SALVAGE {req.row} {req.col}")
    except Exception as exc:
        raise HTTPException(status_code=500, detail=str(exc))


@app.post("/api/orb/{orb_id}")
def collect_orb(orb_id: int):
    try:
        return bridge.send(f"ORB {orb_id}")
    except Exception as exc:
        raise HTTPException(status_code=500, detail=str(exc))


@app.post("/api/reset")
def reset_game():
    try:
        return bridge.send("RESET")
    except Exception as exc:
        raise HTTPException(status_code=500, detail=str(exc))


@app.websocket("/ws/game")
async def websocket_game(ws: WebSocket):
    await ws.accept()
    last_time = asyncio.get_running_loop().time()
    try:
        while True:
            # Non-blocking check for client actions
            try:
                msg = await asyncio.wait_for(ws.receive_text(), timeout=0.005)
                data = json.loads(msg)
                action = data.get("action")
                if action == "deploy":
                    bridge.send(f"DEPLOY {int(data['row'])} {int(data['col'])} {data['hero_id']}")
                elif action == "salvage":
                    bridge.send(f"SALVAGE {int(data['row'])} {int(data['col'])}")
                elif action == "orb":
                    bridge.send(f"ORB {int(data['id'])}")
                elif action == "reset":
                    bridge.send("RESET")
            except asyncio.TimeoutError:
                pass

            now = asyncio.get_running_loop().time()
            dt = min(0.1, max(0.001, now - last_time))
            last_time = now

            state = bridge.send(f"TICK {dt:.4f}")
            await ws.send_json(state)
            await asyncio.sleep(1 / 30)  # ~30 Hz state broadcast
    except WebSocketDisconnect:
        return