import asyncio
import csv
import io
from typing import Annotated

import structlog
from fastapi import APIRouter, HTTPException, Path, Query, status
from fastapi.responses import Response

from ...application.assistant import ask_assistant
from ..deps import DeviceAuth, History, Record
from ..live_cache import get_fan_override, get_live_frame, get_live_vision, set_fan_override
from ..schemas import (
    DEVICE_ID,
    AssistantIn,
    AssistantOut,
    Created,
    DetectionOut,
    DetectionRecordOut,
    DeviceOut,
    FanCommandIn,
    FanCommandOut,
    TelemetryIn,
    TelemetryOut,
)

router = APIRouter(prefix="/devices", tags=["devices"])
log = structlog.get_logger()

DeviceId = Annotated[str, Path(pattern=DEVICE_ID)]
Limit = Annotated[int, Query(ge=1, le=10_000)]
Since = Annotated[str | None, Query(description="ISO timestamp, e.g. 2026-11-22T10:00:00")]


@router.post("/{device_id}/telemetry", response_model=Created, status_code=status.HTTP_201_CREATED,
             dependencies=[DeviceAuth], summary="Store one telemetry sample (LilyGO)")
async def post_telemetry(device_id: DeviceId, body: TelemetryIn, use_case: Record):
    data = body.model_dump(mode="json", exclude_none=True)
    ts = data.pop("ts", None)
    rec = await asyncio.to_thread(use_case.execute, device_id, data, ts)
    log.info("telemetry.stored", device_id=device_id, **data)
    return {"id": rec.id, "ts": rec.ts, "fan_override": get_fan_override(device_id)}


@router.get("/{device_id}/fan-command", response_model=FanCommandOut, summary="Get manual fan override mode")
async def get_fan_command(device_id: DeviceId):
    return FanCommandOut(mode=get_fan_override(device_id))


@router.post("/{device_id}/fan-command", response_model=FanCommandOut, summary="Set manual fan override mode")
async def set_fan_command(device_id: DeviceId, body: FanCommandIn):
    mode = set_fan_override(device_id, body.mode)
    log.info("fan.override", device_id=device_id, mode=mode)
    return FanCommandOut(mode=mode)


@router.get("/{device_id}/telemetry", response_model=list[TelemetryOut], summary="Latest telemetry, newest first")
async def get_telemetry(device_id: DeviceId, history: History, limit: Limit = 100, since: Since = None):
    return [TelemetryOut.of(r) for r in await asyncio.to_thread(history.telemetry, device_id, limit, since)]


@router.get("/{device_id}/telemetry.csv", summary="Export telemetry as CSV")
async def export_telemetry_csv(device_id: DeviceId, history: History, limit: Limit = 1000, since: Since = None):
    records = await asyncio.to_thread(history.telemetry, device_id, limit, since)
    buf = io.StringIO()
    cols = [
        "id", "ts", "gas_raw", "mq2_do", "fan_pwm", "fan_rpm",
        "cigarette", "cigarette_confidence", "battery_v", "battery_pct",
        "gps_valid", "lat", "lon", "state", "mode",
    ]
    writer = csv.DictWriter(buf, fieldnames=cols, extrasaction="ignore")
    writer.writeheader()
    for r in records:
        writer.writerow({"id": r.id, "ts": r.ts, **r.data})
    return Response(
        content=buf.getvalue(),
        media_type="text/csv",
        headers={"Content-Disposition": f'attachment; filename="{device_id}_telemetry.csv"'},
    )


@router.get("/{device_id}/detections", response_model=list[DetectionRecordOut],
            summary="Latest vision results, newest first")
async def get_detections(device_id: DeviceId, history: History, limit: Limit = 100, since: Since = None):
    return [DetectionRecordOut.of(r) for r in await asyncio.to_thread(history.detections, device_id, limit, since)]


@router.get("/{device_id}/live-frame", summary="Latest raw JPEG frame from ESP32-CAM")
async def get_device_live_frame(device_id: DeviceId):
    frame = get_live_frame(device_id)
    if frame is None:
        raise HTTPException(status_code=status.HTTP_404_NOT_FOUND, detail="No live frame received yet")
    return Response(content=frame, media_type="image/jpeg", headers={"Cache-Control": "no-store"})


@router.get("/{device_id}/live-vision", response_model=DetectionOut,
            summary="Latest YOLOv8 detection result for live ESP32-CAM feed")
async def get_device_live_vision(device_id: DeviceId):
    det = get_live_vision(device_id)
    if det is None:
        raise HTTPException(status_code=status.HTTP_404_NOT_FOUND, detail="No live vision result yet")
    return Response(content=det.model_dump_json(), media_type="application/json", headers={"Cache-Control": "no-store"})


@router.get("", response_model=list[DeviceOut], summary="Devices seen so far")
async def list_devices(history: History):
    return await asyncio.to_thread(history.devices)


@router.post("/{device_id}/assistant", response_model=AssistantOut, summary="Ask AirGuard AI Assistant")
async def device_assistant(device_id: DeviceId, body: AssistantIn, history: History):
    tel = await asyncio.to_thread(history.telemetry, device_id, 20, None)
    det = await asyncio.to_thread(history.detections, device_id, 20, None)
    reply, source = await asyncio.to_thread(ask_assistant, device_id, body.message, body.lang, tel, det)
    return AssistantOut(reply=reply, source=source)
