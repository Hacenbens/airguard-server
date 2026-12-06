"""AirGuard AI Assistant: live telemetry & vision analyzer with optional Gemini API."""
import os

import httpx

from ..domain.models import DetectionRecord, TelemetryRecord


def _build_local_reply(
    device_id: str,
    question: str,
    lang: str,
    tel: list[TelemetryRecord],
    det: list[DetectionRecord],
) -> str:
    q = question.lower()
    t0 = tel[0].data if tel else {}
    d0 = det[0].result if det else None

    pos_dets = [d for d in det if d.result.cigarette]
    avg_ms = round(sum(d.result.inference_ms for d in det) / len(det), 1) if det else 0.0
    max_conf = max((d.result.confidence for d in pos_dets), default=0.0)

    state = t0.get("state") or ("alerte" if (d0 and d0.cigarette) else "unknown")
    mode = t0.get("mode", "unknown")
    gas = t0.get("gas_raw")
    fan = t0.get("fan_pwm")
    bat_pct = t0.get("battery_pct")
    bat_v = t0.get("battery_v")
    gps_ok = t0.get("gps_valid")
    lat, lon = t0.get("lat"), t0.get("lon")

    if any(k in q for k in ("بطاري", "battery", "gps", "موقع", "شحن", "طاقة")):
        if lang == "ar":
            bat_txt = f"{bat_pct}% ({bat_v:.2f}V)" if bat_pct is not None and bat_v is not None else "غير متوفرة بعد"
            gps_txt = f"متصل ({lat:.5f}, {lon:.5f})" if gps_ok and lat is not None else "لا توجد إشارة أقمار حالياً"
            warn = " ⚠️ البطارية منخفضة، يُنصح بالشحن." if (bat_pct is not None and bat_pct < 20) else ""
            return f"🔋 بطارية {device_id}: {bat_txt}.{warn}\n📍 GPS: {gps_txt}."
        bat_txt = f"{bat_pct}% ({bat_v:.2f}V)" if bat_pct is not None and bat_v is not None else "not reported yet"
        gps_txt = f"fix ({lat:.5f}, {lon:.5f})" if gps_ok and lat is not None else "no satellite fix"
        return f"🔋 Battery ({device_id}): {bat_txt}.\n📍 GPS: {gps_txt}."

    if any(k in q for k in ("سيجار", "كشف", "cig", "detect", "vision", "رؤية")):
        if lang == "ar":
            return (
                f"📷 تحليل الرؤية للجهاز {device_id}:\n"
                f"- إجمالي الفحوصات الأخيرة: {len(det)} (إيجابية: {len(pos_dets)})\n"
                f"- أعلى نسبة ثقة: {max_conf:.2f} | متوسط زمن الاستدلال: {avg_ms} ms\n"
                f"- آخر نتيجة: {'تم رصد سيجارة 🚨' if (d0 and d0.cigarette) else 'لا توجد سيجارة ✅' if d0 else 'لا توجد بيانات'}"
            )
        return (
            f"📷 Vision summary for {device_id}:\n"
            f"- Recent frames: {len(det)} (cigarettes detected: {len(pos_dets)})\n"
            f"- Peak confidence: {max_conf:.2f} | Avg inference: {avg_ms} ms\n"
            f"- Latest: {'Cigarette detected' if (d0 and d0.cigarette) else 'Clear' if d0 else 'No data'}"
        )

    if any(k in q for k in ("عطل", "مشكلة", "nosrv", "nowifi", "error", "troubleshoot", "تشخيص")):
        if lang == "ar":
            return (
                "🛠️ تشخيص سريع للأعطال:\n"
                "1) إذا ظهر VIS,NOWIFI: تأكد أن ESP32-CAM متصلة بشبكة AirGuard_AP (2.4 GHz).\n"
                "2) إذا ظهر VIS,NOSRV: افتح المنفذ 8000 في جدار الحماية وتأكد من عنوان SERVER_URL.\n"
                "3) خطأ 401: طابق DEVICE_API_KEY بين .env و secrets.h."
            )
        return (
            "🛠️ Quick troubleshooting:\n"
            "1) VIS,NOWIFI: ensure ESP32-CAM is on 2.4 GHz AirGuard_AP.\n"
            "2) VIS,NOSRV: allow TCP port 8000 in firewall & verify SERVER_URL.\n"
            "3) 401 Unauthorized: match DEVICE_API_KEY in .env and secrets.h."
        )

    if lang == "ar":
        gas_txt = f"{gas} (عتبة التنقية 1500 / التنبيه 2600)" if gas is not None else "غير متوفر"
        fan_txt = f"{fan}%" if fan is not None else "-"
        return (
            f"🤖 ملخص حالة {device_id}:\n"
            f"- الحالة: {state} | الوضع: {mode}\n"
            f"- الغاز (MQ-2): {gas_txt} | المروحة: {fan_txt}\n"
            f"- اكتشافات السجائر: {len(pos_dets)} من أصل {len(det)} إطار\n"
            f"- البطارية: {f'{bat_pct}%' if bat_pct is not None else '-'}"
        )
    return (
        f"🤖 Status summary for {device_id}:\n"
        f"- State: {state} | Mode: {mode}\n"
        f"- Gas (MQ-2): {gas if gas is not None else '-'} | Fan: {fan if fan is not None else '-'}%\n"
        f"- Detections: {len(pos_dets)} positive / {len(det)} recent frames"
    )


def ask_assistant(
    device_id: str,
    question: str,
    lang: str,
    tel: list[TelemetryRecord],
    det: list[DetectionRecord],
) -> tuple[str, str]:
    api_key = os.environ.get("GEMINI_API_KEY", "").strip()
    if api_key:
        t0 = tel[0].data if tel else {}
        pos_count = sum(1 for d in det if d.result.cigarette)
        ctx = (
            f"Device={device_id}, latest_telemetry={t0}, "
            f"recent_detections={len(det)}, positive_cigarettes={pos_count}."
        )
        prompt = (
            f"You are AirGuard AI Assistant for a smart air-filtering totem. "
            f"Reply concisely in {'Arabic' if lang == 'ar' else 'English'}.\n"
            f"Live context: {ctx}\nUser question: {question}"
        )
        try:
            r = httpx.post(
                f"https://generativelanguage.googleapis.com/v1beta/models/gemini-2.5-flash:generateContent?key={api_key}",
                json={"contents": [{"parts": [{"text": prompt}]}]},
                timeout=8.0,
            )
            if r.status_code == 200:
                text = r.json()["candidates"][0]["content"]["parts"][0]["text"].strip()
                if text:
                    return text, "gemini"
        except Exception:
            pass

    return _build_local_reply(device_id, question, lang, tel, det), "local"
