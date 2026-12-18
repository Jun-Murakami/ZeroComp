// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
import { Button } from '@mui/material';
import type { RemoteInfo } from '../hooks/useRemote';

/**
 * ヘッダーの Remote ボタン: 押すと ON/OFF。
 * - OFF（利用者が切った）: 枠だけ "Remote"
 * - Auto（ハブの起動待ち。ハブが動けば自動でつながる）: 枠だけ "Remote: Auto"
 * - Waiting（接続処理中）: secondary（amber）
 * - ON（接続済み）: 隣のクレジット（text.secondary）と同じ色を背景に
 */
export function RemoteButton({ info, onToggle }: { info: RemoteInfo; onToggle: () => void }) {
  if (!info.available) return null;
  const outlined = !info.running;
  const label = info.connected
    ? 'Remote: ON'
    : info.running
      ? 'Remote: Waiting'
      : info.enabled
        ? 'Remote: Auto'
        : 'Remote';
  return (
    <Button
      size='small'
      variant={outlined ? 'outlined' : 'contained'}
      color={info.running && !info.connected ? 'secondary' : 'inherit'}
      onClick={onToggle}
      title={`JmRemote: ${info.status}`}
      sx={{
        minWidth: 0,
        flexShrink: 0,
        px: 1,
        py: 0.15,
        fontSize: '0.68rem',
        lineHeight: 1.4,
        ...(outlined
          ? {
              color: info.enabled ? 'text.primary' : 'text.secondary',
              borderColor: info.enabled ? 'text.secondary' : 'rgba(255,255,255,0.2)',
            }
          : {}),
        ...(info.connected
          ? {
              bgcolor: 'text.secondary',
              color: 'background.paper', // #252525: 灰色の背景でも読める濃さ
              boxShadow: 'none',
              '&:hover': { bgcolor: 'text.primary', boxShadow: 'none' },
            }
          : {}),
      }}
    >
      {label}
    </Button>
  );
}
