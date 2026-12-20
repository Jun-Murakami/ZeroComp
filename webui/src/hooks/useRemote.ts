// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
import { useCallback, useEffect, useState } from 'react';
import { juceBridge, openUrl } from '../bridge/juce';
import { showDialog } from '../store/dialogStore';

/** JmRemote Hub の入手先（Remote ボタンを押したときにハブが動いていなければ案内する） */
export const JMREMOTE_HUB_DOWNLOAD_URL = 'https://jun-murakami.web.app/apps/remotehub';

/** スマホリモート（JmRemote）の状態。native 側 remote_action / "remoteStatus" イベントと同じ形。 */
export interface RemoteInfo {
  /** このビルドにリモート機能が入っているか（ZEROCOMP_ENABLE_REMOTE） */
  available: boolean;
  /** 利用者が OFF にしていない（JmRemote Hub が動いていれば自動でつながる） */
  enabled: boolean;
  /** 接続処理が動いている（ハブを見つけた） */
  running: boolean;
  /** ハブに登録済み */
  connected: boolean;
  status: string;
}

const OFF: RemoteInfo = { available: false, enabled: false, running: false, connected: false, status: 'Off' };

function toInfo(v: unknown): RemoteInfo {
  if (!v || typeof v !== 'object') return OFF;
  const o = v as Record<string, unknown>;
  return {
    available: Boolean(o.available),
    enabled: Boolean(o.enabled),
    running: Boolean(o.running),
    connected: Boolean(o.connected),
    status: typeof o.status === 'string' ? o.status : 'Off',
  };
}

/**
 * Remote ON/OFF・接続状態と、スマホからの Identify（枠の点滅）を扱う。
 * Web デモ（isWebMode）では何もしない。
 */
export function useRemote(isWebMode: boolean) {
  const [info, setInfo] = useState<RemoteInfo>(OFF);
  const [identifyFlash, setIdentifyFlash] = useState(false);

  // Justified effect: native のイベント（状態変化・Identify）購読と初回の状態取得。
  useEffect(() => {
    if (isWebMode) return;
    let flashTimer: number | undefined;
    const statusId = juceBridge.addEventListener('remoteStatus', (d: unknown) => setInfo(toInfo(d)));
    const identifyId = juceBridge.addEventListener('remoteIdentify', () => {
      setIdentifyFlash(true);
      window.clearTimeout(flashTimer);
      flashTimer = window.setTimeout(() => setIdentifyFlash(false), 1200);
    });
    void juceBridge.callNative('remote_action', 'status').then((r: unknown) => setInfo(toInfo(r)));
    return () => {
      juceBridge.removeEventListener(statusId);
      juceBridge.removeEventListener(identifyId);
      window.clearTimeout(flashTimer);
    };
  }, [isWebMode]);

  // Remote ボタン: JmRemote Hub が動いていれば ON / OFF を切り替える。動いていなければ切り替えず、
  //  ハブが必要なことを伝えて入手先へ案内する（Download で OS のブラウザを開き、Remote を自動接続に
  //  戻しておく。ハブを起動すればそのままつながる）。
  //  接続待ち（Remote: Waiting）のときは、ハブの有無に関わらずその場で OFF にする
  const toggle = useCallback(async () => {
    const checked = (await juceBridge.callNative('remote_action', 'check_hub')) as
      | { hubRunning?: unknown }
      | null
      | undefined;
    const now = toInfo(checked);
    setInfo(now);
    if (now.running && !now.connected) {
      setInfo(toInfo(await juceBridge.callNative('remote_action', 'set', false)));
      return;
    }
    if (checked?.hubRunning !== true) {
      const choice = await showDialog({
        title: 'JmRemote Hub',
        content:
          'Remote control from an external device requires the JmRemote Hub app.\n\n' +
          'If it is already installed, start it and this plugin connects by itself.',
        primaryButton: { text: 'Download', color: 'primary', variant: 'contained' },
        secondaryButton: { text: 'Cancel' },
      });
      if (choice === 'Download') {
        void openUrl(JMREMOTE_HUB_DOWNLOAD_URL);
        if (!toInfo(checked).enabled) setInfo(toInfo(await juceBridge.callNative('remote_action', 'set', true)));
      }
      return;
    }
    const r = await juceBridge.callNative('remote_action', 'toggle');
    setInfo(toInfo(r));
  }, []);

  return { info, toggle, identifyFlash };
}
