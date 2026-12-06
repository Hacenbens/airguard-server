"""Simulates an AirGuard totem (ESP32-CAM + LilyGO) against the local server."""
import argparse
import os
import time
from pathlib import Path

import httpx


def load_api_key(root: Path) -> str:
    env_file = root / ".env"
    if env_file.exists():
        for line in env_file.read_text(encoding="utf-8").splitlines():
            if line.startswith("DEVICE_API_KEY="):
                return line.split("=", 1)[1].strip()
    return os.environ.get("DEVICE_API_KEY", "")


def main() -> None:
    root = Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(description="Simulate AirGuard ESP32-CAM + LilyGO totem")
    parser.add_argument("--url", default="http://127.0.0.1:8000")
    parser.add_argument("--device-id", default="totem1")
    parser.add_argument("--cycles", type=int, default=3, help="Number of cycles (0 = forever)")
    parser.add_argument("--interval", type=float, default=1.5)
    args = parser.parse_args()

    api_key = load_api_key(root)
    if not api_key:
        raise SystemExit("DEVICE_API_KEY not found in .env or environment")

    fixture = (root / "tests" / "fixtures" / "cigarette.jpg").read_bytes()
    headers = {"X-API-Key": api_key, "X-Device-Id": args.device_id}

    i = 0
    with httpx.Client(base_url=args.url, timeout=10.0) as client:
        while args.cycles == 0 or i < args.cycles:
            i += 1
            det = client.post(
                "/api/v1/vision/detect",
                headers={**headers, "Content-Type": "image/jpeg"},
                content=fixture,
            ).json()

            cig = bool(det.get("cigarette", False))
            conf = float(det.get("confidence", 0.0))
            gas_raw = 2750 if cig else 1200
            state = "alerte" if cig else "veille"
            fan_pwm = 100 if cig else 0

            print(f"[CAM -> LilyGO] VIS,OK,{int(cig)},{conf:.2f}")
            client.post(
                f"/api/v1/devices/{args.device_id}/telemetry",
                headers={"X-API-Key": api_key},
                json={
                    "gas_raw": gas_raw,
                    "fan_pwm": fan_pwm,
                    "cigarette": cig,
                    "cigarette_confidence": conf,
                    "state": state,
                    "mode": "sensors_vision",
                },
            ).raise_for_status()
            print(f"[LilyGO -> Server] state={state} gas={gas_raw} fan={fan_pwm}% cig={cig}")
            if args.cycles == 0 or i < args.cycles:
                time.sleep(args.interval)


if __name__ == "__main__":
    main()
