// Bone anchor set: a table of (bone, position) records.

import type { ViewProps } from '../../ui/views.ts';
import type { AnchorSet } from './index.ts';

export default function AnchorView(props: ViewProps<AnchorSet>) {
  const v = props.decoded.value;
  return (
    <div class="mv-doc">
      <h4>Anchors ({v.anchors.length})</h4>
      <table class="mv-table">
        <thead>
          <tr>
            <th>#</th>
            <th>Bone</th>
            <th>x</th>
            <th>y</th>
            <th>z</th>
          </tr>
        </thead>
        <tbody>
          {v.anchors.map((a, i) => (
            <tr key={i}>
              <td>{i}</td>
              <td>{a.bone}</td>
              <td>{a.x.toFixed(3)}</td>
              <td>{a.y.toFixed(3)}</td>
              <td>{a.z.toFixed(3)}</td>
            </tr>
          ))}
        </tbody>
      </table>
    </div>
  );
}
