"use client";

import { useEffect, useState } from "react";
import { Lightbulb, Sun } from "lucide-react";
import { useAdmin } from "@/components/AdminProvider";
import { useStatusContext } from "@/components/StatusProvider";
import { Card } from "@/components/ui/Card";
import { StatusPill } from "@/components/ui/StatusPill";
import { BUTTON } from "@/components/ui/styles";
import type { LampMode } from "@/lib/types";

const MODES: { value: LampMode; label: string }[] = [
  { value: "auto", label: "Auto (gelap)" },
  { value: "on", label: "Selalu ON" },
  { value: "off", label: "Selalu OFF" },
];

export function LampControlCard() {
  const { data, refresh } = useStatusContext();
  const { adminFetch } = useAdmin();
  const mode = data?.lamp_mode ?? data?.settings.lamp_mode ?? "auto";
  const threshold = data?.settings.ldr_threshold ?? 1800;
  const ldr = data?.ldr ?? null;
  const lampOn = data?.lamp_on ?? null;
  const [thresholdDraft, setThresholdDraft] = useState(threshold);
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState<string | null>(null);

  useEffect(() => {
    setThresholdDraft(threshold);
  }, [threshold]);

  async function patch(body: Record<string, unknown>) {
    setBusy(true);
    setError(null);
    try {
      const res = await adminFetch("/api/settings", {
        method: "PATCH",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify(body),
      });
      if (!res.ok) {
        const json = (await res.json().catch(() => null)) as { error?: string } | null;
        throw new Error(json?.error ?? "Gagal menyimpan");
      }
      refresh();
    } catch (err) {
      setError(err instanceof Error ? err.message : "Gagal menyimpan");
    } finally {
      setBusy(false);
    }
  }

  const offline = data !== null && (data.device?.online === false || data.reading === null);
  // Modul LM393: terang = AO tinggi, gelap = AO rendah.
  const dark = ldr === null ? null : ldr <= thresholdDraft;
  const subtitle = !data
    ? "Memuat status…"
    : offline
      ? "Perangkat offline — mode diterapkan saat online."
      : mode === "on"
        ? "Lampu dipaksa menyala."
        : mode === "off"
          ? "Lampu dipaksa mati."
          : "Lampu menyala otomatis saat ruangan gelap.";

  return (
    <Card className="flex flex-col gap-3">
      <div className="flex flex-wrap items-center justify-between gap-2">
        <div>
          <h2 className="flex items-center gap-1.5 text-sm font-semibold text-ink md:text-[15px]">
            <Lightbulb size={16} strokeWidth={1.5} /> Kontrol Lampu
          </h2>
          <p className="mt-0.5 text-xs text-ink-secondary">{subtitle}</p>
        </div>
        <StatusPill tone={lampOn === 1 ? "success" : "neutral"}>
          {lampOn === 1 ? "Lampu ON" : lampOn === 0 ? "Lampu OFF" : "Lampu —"}
        </StatusPill>
      </div>

      <div className="grid grid-cols-3 gap-2">
        {MODES.map((m) => (
          <button
            key={m.value}
            type="button"
            disabled={busy}
            aria-pressed={mode === m.value}
            onClick={() => patch({ lamp_mode: m.value })}
            className={`rounded-md px-2 py-2 text-[12px] font-semibold transition-colors disabled:opacity-50 ${
              mode === m.value ? "bg-primary text-white" : "bg-surface-muted text-ink-secondary hover:text-ink"
            }`}
          >
            {m.label}
          </button>
        ))}
      </div>

      <div className="flex flex-wrap items-center gap-x-4 gap-y-1 text-xs text-ink-secondary">
        <span className="flex items-center gap-1.5">
          <Sun size={14} strokeWidth={1.5} /> Cahaya: {ldr ?? "—"}
          {dark === null ? "" : ` (${dark ? "Gelap" : "Terang"})`}
        </span>
        <span>Ambang: {thresholdDraft}</span>
      </div>

      <div className="flex items-center gap-2">
        <input
          type="range"
          min={250}
          max={3900}
          step={50}
          value={thresholdDraft}
          onChange={(e) => setThresholdDraft(Number(e.target.value))}
          className="flex-1 accent-primary"
          aria-label="Ambang cahaya"
        />
        <button
          type="button"
          disabled={busy || thresholdDraft === threshold}
          onClick={() => patch({ ldr_threshold: thresholdDraft })}
          className={`${BUTTON.secondary} !px-3 !py-1.5 text-xs`}
        >
          Simpan ambang
        </button>
      </div>

      {error && (
        <p role="alert" className="text-xs font-medium text-danger">
          {error}
        </p>
      )}
      <p className="text-[11px] text-ink-muted">
        Mode Auto: gelap → ON, terang → OFF. Nilai LDR {ldr ?? "—"} (modul LM393: gelap = angka rendah).
      </p>
    </Card>
  );
}
