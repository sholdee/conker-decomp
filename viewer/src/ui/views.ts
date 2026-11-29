// UI-side view registry: format id -> lazy view component. Formats without a view get the hex view.
// Views are lazy so three.js and friends load only when needed.

import type { ComponentType } from 'preact';
import type { Decoded } from '../core/asset.ts';
import type { AssetInfo } from '../worker/protocol.ts';
import type { Client } from './client.ts';

export interface ViewProps<T = unknown> {
  asset: AssetInfo;
  decoded: Decoded<T>;
  client: Client;
  /** Navigate to another asset. */
  open: (id: string) => void;
}

export type ViewLoader = () => Promise<{ default: ComponentType<ViewProps<any>> }>;

export const VIEWS: Record<string, ViewLoader> = {
  // 'texture': () => import('../formats/texture/View.tsx'),
  'anim-clip': () => import('../formats/anim/ClipView.tsx'),
  'anim-table': () => import('../formats/anim/TableView.tsx'),
  'vertex-morph': () => import('../formats/anim/MorphView.tsx'),
};

// Note for view authors: Preact 11 does not append "px" to numeric style values. Write `${n}px`.
