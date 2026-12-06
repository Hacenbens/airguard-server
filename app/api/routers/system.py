from pathlib import Path

from fastapi import APIRouter, Request
from fastapi.responses import HTMLResponse

router = APIRouter(tags=["system"])
_DASHBOARD_HTML = (Path(__file__).resolve().parent.parent / "dashboard.html").read_text(encoding="utf-8")


@router.get("/", response_class=HTMLResponse, include_in_schema=False)
@router.get("/dashboard", response_class=HTMLResponse, summary="Live AirGuard web dashboard")
async def dashboard():
    return HTMLResponse(_DASHBOARD_HTML)


@router.get("/health")
async def health(request: Request):
    return {"status": "ok", "model": request.app.state.container.settings.model_path.name}
