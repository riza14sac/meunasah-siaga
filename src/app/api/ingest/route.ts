import { NextRequest, NextResponse } from "next/server";
import { deviceKeyMatches } from "@/lib/auth";
import { getDb } from "@/lib/db";
import { buildDeviceConfig } from "@/lib/device";
import { insertDeviceReading, parseDeviceReading } from "@/lib/deviceReadings";
import { HttpError, readBody, route } from "@/lib/http";
import { ingestReading, parseIngest } from "@/lib/ingest";
import { getActiveSchedule } from "@/lib/schedule";
import { getSettings } from "@/lib/settings";

export const dynamic = "force-dynamic";

/** The full payload (firmware/esp32_contoh) carries battery and PLN data too. */
function isFullPayload(body: Record<string, unknown>): boolean {
  return "bat_voltage" in body || "bat_percent" in body || "pln_on" in body;
}

/**
 * The ESP32 posts here every few seconds. A compact payload is stored in
 * `device_readings` for the Monitor Baterai page; a full payload also updates
 * battery, blackouts and test sessions and gets the device settings back.
 */
export const POST = route(async (request: NextRequest) => {
  if (!deviceKeyMatches(request)) {
    if (!process.env.DEVICE_API_KEY) console.warn("DEVICE_API_KEY belum diatur di .env.local");
    throw new HttpError(401, "Kunci API salah");
  }
  const now = Date.now();
  const body = await readBody(request);
  const db = await getDb();

  if (!isFullPayload(body)) {
    const parsed = parseDeviceReading(body);
    const id = await insertDeviceReading(db, parsed, now);
    await db.execute({
      sql: `INSERT INTO device_status (device_id, last_seen, rssi, fw)
            VALUES (?, ?, ?, NULL)
            ON CONFLICT (device_id) DO UPDATE SET last_seen = excluded.last_seen, rssi = excluded.rssi`,
      args: [parsed.device_id, new Date(now).toISOString(), parsed.rssi],
    });
    const settings = await getSettings(db);
    return NextResponse.json({
      ok: true,
      id,
      lamp_mode: settings.lamp_mode,
      ldr_threshold: settings.ldr_threshold,
    });
  }

  const payload = parseIngest(body, now);
  const [settings, schedule] = await Promise.all([getSettings(db), getActiveSchedule(db)]);
  await ingestReading(db, payload, now, settings, schedule.slots);
  // Backfilled readings (with `ts`) are history, not live generator data.
  const id =
    payload.tsMs === null
      ? await insertDeviceReading(
          db,
          {
            device_id: payload.device_id,
            gen_voltage: payload.gen_voltage,
            gen_current: payload.gen_current ?? 0,
            rssi: payload.rssi,
            lamp_on: null,
            ldr: null,
          },
          now
        )
      : null;

  return NextResponse.json({ ok: true, id, ...buildDeviceConfig(settings, schedule.slots) });
});
