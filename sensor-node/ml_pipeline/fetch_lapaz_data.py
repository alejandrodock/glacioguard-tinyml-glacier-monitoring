#!/usr/bin/env python3
"""
GlacioGuard-Bolivia :: Descarga y exportación de datos reales de La Paz / Charquini
===================================================================================

Fuentes científicas oficiales (acceso abierto, sin claves privadas):
  1. ECMWF ERA5 / ERA5-Land vía Open-Meteo Historical Weather API
     (reánalisis meteorológico europeo de alta resolución ~9 km, horario,
      zona horaria America/La_Paz UTC-4).
     - Glaciar Charquini, Cordillera Real (-16.290, -68.120)
     - Ciudad de La Paz / El Alto (-16.510, -68.180)
  2. NASA POWER (Langley Research Center, MERRA-2 / GEOS, horario)
     - Glaciar Charquini (-16.290, -68.120) para validación cruzada.

Exporta a ml_pipeline/dataset/:
  - lapaz_charquini_era5_hourly.csv        Serie horaria completa (2020-2025)
  - lapaz_elalto_era5_hourly.csv           Serie horaria La Paz / El Alto (2020-2025)
  - lapaz_charquini_nasa_power_hourly.csv  Serie horaria NASA POWER (2020-2024)
  - glacier_temperature.csv                Serie principal 4 tomas/día (cada 6 h:
                                           00:00, 06:00, 12:00, 18:00 America/La_Paz)
  - lapaz_sources_metadata.json            Trazabilidad, estadísticas y SHA-256
"""
from __future__ import annotations

import csv
import hashlib
import json
import math
import urllib.parse
import urllib.request
from datetime import datetime, timezone, timedelta
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
DATASET_DIR = HERE / "dataset"

# Coordenadas oficiales (Cordillera Real / La Paz, Bolivia)
CHARQUINI_LAT = -16.290
CHARQUINI_LON = -68.120
CHARQUINI_TARGET_ELEV_M = 5150.0  # Zona glaciar Charquini (~4900-5390 m s.n.m.)

ELALTO_LAT = -16.510
ELALTO_LON = -68.180

START_DATE = "2020-01-01"
END_DATE = "2025-12-31"
NASA_START = "20200101"
NASA_END = "20241231"

# Gradiente térmico vertical estándar en Andes tropicales (°C / 1000 m)
# Solo se aplica si la elevación DEM de la celda difiere de CHARQUINI_TARGET_ELEV_M.
LAPSE_RATE_C_PER_KM = 6.5

SLOT_HOURS = (0, 6, 12, 18)
SLOT_NAMES = {
    0: "madrugada_00h",
    1: "amanecer_06h",
    2: "mediodia_12h",
    3: "atardecer_18h",
}


def fetch_json(url: str, timeout: int = 60) -> dict:
    req = urllib.request.Request(
        url,
        headers={"User-Agent": "GlacioGuard-Bolivia/1.0 (IEEE-HART-2026)"},
    )
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        return json.loads(resp.read().decode("utf-8"))


def sha256_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def download_open_meteo(lat: float, lon: float, start: str, end: str,
                        elevation: float | None = None) -> dict:
    params = {
        "latitude": f"{lat:.4f}",
        "longitude": f"{lon:.4f}",
        "start_date": start,
        "end_date": end,
        "hourly": "temperature_2m,relative_humidity_2m,surface_pressure,shortwave_radiation",
        "timezone": "America/La_Paz",
    }
    if elevation is not None:
        params["elevation"] = f"{elevation:.0f}"
    url = "https://archive-api.open-meteo.com/v1/archive?" + urllib.parse.urlencode(params)
    print(f"[fetch] Open-Meteo ERA5-Land: {url}")
    data = fetch_json(url, timeout=90)
    data["_source_url"] = url
    return data


def download_nasa_power(lat: float, lon: float, start: str, end: str) -> dict:
    params = {
        "parameters": "T2M",
        "community": "RE",
        "longitude": f"{lon:.4f}",
        "latitude": f"{lat:.4f}",
        "start": start,
        "end": end,
        "format": "JSON",
        "time-standard": "LST",
    }
    url = "https://power.larc.nasa.gov/api/temporal/hourly/point?" + urllib.parse.urlencode(params)
    print(f"[fetch] NASA POWER MERRA-2:   {url}")
    data = fetch_json(url, timeout=120)
    data["_source_url"] = url
    return data


def write_era5_csv(data: dict, out_path: Path, lapse_delta_m: float = 0.0) -> tuple[list[tuple[str, float]], dict]:
    hourly = data["hourly"]
    times = hourly["time"]
    temps = hourly["temperature_2m"]
    rh = hourly.get("relative_humidity_2m", [None] * len(times))
    pres = hourly.get("surface_pressure", [None] * len(times))
    rad = hourly.get("shortwave_radiation", [None] * len(times))

    # Si se corrige elevación: T_glaciar = T_grid - lapse_rate * (delta_m / 1000)
    offset_c = -(LAPSE_RATE_C_PER_KM * (lapse_delta_m / 1000.0))

    rows: list[tuple[str, float]] = []
    with out_path.open("w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["timestamp", "temp_c", "temp_raw_grid_c", "rh_pct", "pressure_hpa", "shortwave_wm2"])
        for t, tc, h, p, r in zip(times, temps, rh, pres, rad):
            if tc is None or not math.isfinite(float(tc)):
                continue
            tc_raw = float(tc)
            tc_adj = tc_raw + offset_c
            ts_iso = f"{t}:00-04:00" if len(t) == 16 else t
            w.writerow([
                ts_iso,
                f"{tc_adj:.4f}",
                f"{tc_raw:.4f}",
                "" if h is None else f"{float(h):.1f}",
                "" if p is None else f"{float(p):.1f}",
                "" if r is None else f"{float(r):.1f}",
            ])
            rows.append((ts_iso, tc_adj))

    vals = np.array([v for _, v in rows], dtype=np.float64)
    stats = {
        "file": out_path.name,
        "sha256": sha256_file(out_path),
        "samples": int(vals.size),
        "api_elevation_m": float(data.get("elevation", 0.0)),
        "lapse_delta_m": float(lapse_delta_m),
        "lapse_offset_c": float(offset_c),
        "min_c": float(vals.min()),
        "max_c": float(vals.max()),
        "mean_c": float(vals.mean()),
        "std_c": float(vals.std()),
        "source_url": data["_source_url"],
    }
    return rows, stats


def write_nasa_csv(data: dict, out_path: Path) -> tuple[dict[str, float], dict]:
    t2m = data["properties"]["parameter"]["T2M"]
    elev = float(data["geometry"]["coordinates"][2])
    by_ts: dict[str, float] = {}
    vals = []
    with out_path.open("w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["timestamp", "temp_c"])
        for k in sorted(t2m.keys()):
            v = float(t2m[k])
            if v <= -900.0 or not math.isfinite(v):
                continue
            # k formato YYYYMMDDHH en hora solar local (LST ~ UTC-4.54 en -68.12)
            dt_obj = datetime.strptime(k, "%Y%m%d%H")
            ts_iso = dt_obj.strftime("%Y-%m-%dT%H:00:00-04:00")
            w.writerow([ts_iso, f"{v:.4f}"])
            by_ts[ts_iso] = v
            vals.append(v)

    arr = np.array(vals, dtype=np.float64)
    stats = {
        "file": out_path.name,
        "sha256": sha256_file(out_path),
        "samples": int(arr.size),
        "grid_elevation_m": elev,
        "min_c": float(arr.min()),
        "max_c": float(arr.max()),
        "mean_c": float(arr.mean()),
        "std_c": float(arr.std()),
        "source_url": data["_source_url"],
    }
    return by_ts, stats


def main() -> None:
    DATASET_DIR.mkdir(parents=True, exist_ok=True)

    # 1) Glaciar Charquini (ERA5-Land con elevación objetivo 5150 m s.n.m.)
    charq_data = download_open_meteo(
        CHARQUINI_LAT, CHARQUINI_LON, START_DATE, END_DATE,
        elevation=CHARQUINI_TARGET_ELEV_M,
    )
    charq_elev = float(charq_data.get("elevation", CHARQUINI_TARGET_ELEV_M))
    lapse_delta = CHARQUINI_TARGET_ELEV_M - charq_elev
    charq_rows, charq_stats = write_era5_csv(
        charq_data,
        DATASET_DIR / "lapaz_charquini_era5_hourly.csv",
        lapse_delta_m=lapse_delta,
    )
    print(f"[ok] Charquini ERA5-Land: {charq_stats['samples']} h, elev={charq_elev:.0f} m, "
          f"mean={charq_stats['mean_c']:.2f} °C [{charq_stats['min_c']:.2f}, {charq_stats['max_c']:.2f}]")

    # 2) La Paz / El Alto (ERA5-Land, referencia urbana/altiplano)
    elalto_data = download_open_meteo(ELALTO_LAT, ELALTO_LON, START_DATE, END_DATE)
    _, elalto_stats = write_era5_csv(
        elalto_data,
        DATASET_DIR / "lapaz_elalto_era5_hourly.csv",
        lapse_delta_m=0.0,
    )
    print(f"[ok] La Paz / El Alto ERA5-Land: {elalto_stats['samples']} h, "
          f"elev={elalto_stats['api_elevation_m']:.0f} m, "
          f"mean={elalto_stats['mean_c']:.2f} °C [{elalto_stats['min_c']:.2f}, {elalto_stats['max_c']:.2f}]")

    # 3) NASA POWER (validación cruzada independiente en Charquini)
    nasa_stats: dict | None = None
    corr_era5_nasa: float | None = None
    try:
        nasa_data = download_nasa_power(CHARQUINI_LAT, CHARQUINI_LON, NASA_START, NASA_END)
        nasa_map, nasa_stats = write_nasa_csv(
            nasa_data,
            DATASET_DIR / "lapaz_charquini_nasa_power_hourly.csv",
        )
        print(f"[ok] Charquini NASA POWER: {nasa_stats['samples']} h, "
              f"elev={nasa_stats['grid_elevation_m']:.0f} m, "
              f"mean={nasa_stats['mean_c']:.2f} °C [{nasa_stats['min_c']:.2f}, {nasa_stats['max_c']:.2f}]")
        # Correlación Pearson sobre timestamps comunes
        common_a, common_b = [], []
        for ts, v in charq_rows:
            if ts in nasa_map:
                common_a.append(v)
                common_b.append(nasa_map[ts])
        if len(common_a) > 100:
            corr_era5_nasa = float(np.corrcoef(common_a, common_b)[0, 1])
            print(f"[check] Correlación ERA5-Land vs NASA POWER ({len(common_a)} h): r = {corr_era5_nasa:.4f}")
    except Exception as exc:
        print(f"[warn] NASA POWER no disponible ({exc}); se continúa con ERA5-Land.")

    # 4) Exportar dataset principal de 4 tomas cada 24 h (00:00, 06:00, 12:00, 18:00 BOT)
    main_csv = DATASET_DIR / "glacier_temperature.csv"
    slot_vals: dict[int, list[float]] = {0: [], 1: [], 2: [], 3: []}
    n_6h = 0
    with main_csv.open("w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["timestamp", "temp_c", "slot"])
        for ts, temp_c in charq_rows:
            # ts = YYYY-MM-DDTHH:00:00-04:00
            hour = int(ts[11:13])
            if hour in SLOT_HOURS:
                slot = hour // 6
                w.writerow([ts, f"{temp_c:.4f}", slot])
                slot_vals[slot].append(temp_c)
                n_6h += 1

    slot_summary = {}
    for s in range(4):
        arr = np.array(slot_vals[s], dtype=np.float64)
        slot_summary[str(s)] = {
            "name": SLOT_NAMES[s],
            "hour_bot": SLOT_HOURS[s],
            "samples": int(arr.size),
            "mean_c": float(arr.mean()),
            "std_c": float(arr.std()),
            "min_c": float(arr.min()),
            "max_c": float(arr.max()),
        }
        print(f"  Slot {s} ({SLOT_NAMES[s]:13s}, {SLOT_HOURS[s]:02d}:00 BOT): "
              f"n={arr.size}  mean={arr.mean():+.2f} °C  std={arr.std():.2f} °C  "
              f"rango=[{arr.min():+.2f}, {arr.max():+.2f}] °C")

    meta = {
        "generated_utc": datetime.now(timezone.utc).isoformat(),
        "location": "Glaciar Charquini / Cordillera Real, La Paz, Bolivia",
        "coordinates": {"lat": CHARQUINI_LAT, "lon": CHARQUINI_LON, "target_elevation_m": CHARQUINI_TARGET_ELEV_M},
        "sampling_schedule": {
            "samples_per_24h": 4,
            "period_hours": 6,
            "period_seconds": 21600,
            "hours_bot_utc_minus_4": list(SLOT_HOURS),
        },
        "primary_dataset": {
            "file": main_csv.name,
            "sha256": sha256_file(main_csv),
            "samples": n_6h,
            "slots": slot_summary,
        },
        "sources": {
            "era5_land_charquini": charq_stats,
            "era5_land_lapaz_elalto": elalto_stats,
            "nasa_power_charquini": nasa_stats,
            "pearson_r_era5_vs_nasa": corr_era5_nasa,
        },
    }
    meta_path = DATASET_DIR / "lapaz_sources_metadata.json"
    meta_path.write_text(json.dumps(meta, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"[ok] Dataset 6 h exportado en {main_csv} ({n_6h} muestras) y metadatos en {meta_path}")


if __name__ == "__main__":
    main()
