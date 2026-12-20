// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Jun Murakami
import React from 'react';
import { Button, Tooltip } from '@mui/material';
import { useAutoMakeup } from '../hooks/useAutoMakeup';

// Auto Makeup の ON/OFF ボタン（ON の間は補償量を表示）。
//  THRESHOLD / RATIO / AUTO_MAKEUP の購読はこのボタンに閉じる（App が購読すると、フェーダーを
//  動かすたびに App 全体が再レンダする）。
export const AutoMakeupButton: React.FC = () => {
  const { on: autoMakeupOn, setOn: setAutoMakeup, makeupDb: autoMakeupDb } = useAutoMakeup();

  return (
    <Tooltip title='Auto Makeup — compensate gain from threshold & ratio' arrow>
      <Button
        onClick={() => setAutoMakeup(!autoMakeupOn)}
        size='small'
        variant='contained'
        aria-pressed={autoMakeupOn}
        sx={{
          mt: 0.5,
          textTransform: 'none',
          minWidth: 115,
          px: 1,
          py: 0.1,
          height: 22,
          fontSize: '0.72rem',
          fontWeight: autoMakeupOn ? 600 : 400,
          border: '1px solid',
          borderColor: autoMakeupOn ? 'primary.main' : 'divider',
          backgroundColor: autoMakeupOn ? 'primary.main' : 'transparent',
          color: autoMakeupOn ? 'background.paper' : 'text.secondary',
          '&:hover': { backgroundColor: autoMakeupOn ? 'primary.dark' : 'grey.700' },
        }}
      >
        {autoMakeupOn ? `Makeup  +${autoMakeupDb.toFixed(1)} dB` : 'Makeup'}
      </Button>
    </Tooltip>
  );
};
