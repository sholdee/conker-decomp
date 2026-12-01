// Model definition: every ModelDef field, then the expression records.

import type { ViewProps } from '../../ui/views.ts';
import type { ModelDefValue } from './index.ts';

export default function ModelDefView(props: ViewProps<ModelDefValue>) {
  const v = props.decoded.value;
  return (
    <div class="mv-doc">
      {v.model && (
        <p>
          <button class="btn small primary" onClick={() => props.open(v.model!)}>
            Open the model
          </button>
        </p>
      )}
      <h4>ModelDef</h4>
      <table class="mv-table">
        <thead>
          <tr>
            <th>Offset</th>
            <th>Field</th>
            <th>Value</th>
            <th>Meaning</th>
          </tr>
        </thead>
        <tbody>
          {v.fields.map((f) => (
            <tr key={f.offset}>
              <td>0x{f.offset.toString(16).toUpperCase().padStart(2, '0')}</td>
              <td>
                <code>{f.name}</code>
              </td>
              <td>{f.value}</td>
              <td class="fine">{f.note}</td>
            </tr>
          ))}
        </tbody>
      </table>
      {v.expressions.length > 0 && (
        <>
          <h4>Expressions ({v.expressions.length})</h4>
          <table class="mv-table">
            <thead>
              <tr>
                <th>#</th>
                <th>Eye textures</th>
                <th>morphTarget</th>
                <th>Morph duration</th>
                <th>Action</th>
                <th>Action param</th>
                <th>Swap textures</th>
              </tr>
            </thead>
            <tbody>
              {v.expressions.map((e, i) => (
                <tr key={i}>
                  <td>{i}</td>
                  <td>{e.eyeCode.join(', ')}</td>
                  <td>{e.morphTarget}</td>
                  <td>{e.morphDuration}</td>
                  <td>{e.action || '–'}</td>
                  <td>{e.actionParam}</td>
                  <td>{e.swapTexture.map((x) => x || 'default').join(', ')}</td>
                </tr>
              ))}
            </tbody>
          </table>
        </>
      )}
    </div>
  );
}
