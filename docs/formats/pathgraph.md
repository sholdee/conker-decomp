# Path graphs (bank 0x19)

Decoder: `viewer/src/formats/pathgraph/index.ts`. Format `pathgraph`. Source:
`src/game/Path/PathGraph/pathgraph.c`.

`path_load(id)` loads `rom_loadPath(NULL, 2, 25, id)`, one file per level (33 levels have one). Layout:

```
PathGraph { s16 count; s16 unk2; PathNode nodes[count]; }   // pathgraph.c
PathNode  { s16 x, y, z; u8 layer; u8 id; u8 unk8; u8 links[5]; u8 type; u8 param; }   // structs.h, 0x10 bytes
```

| field | use in the C |
|---|---|
| `x, y, z` | node position; `path_search` uses the 3D distance as the edge cost |
| `layer` | height band (`path_splitBands`, `path_getLayerAt`); up to six bands |
| `id` | the node's level/script id (`mp_findNodeById`) |
| `unk8` | `path_getNextNode`: `unk8 * 2` is the node's size |
| `links[5]` | neighbour node indices, 0xFF = none |
| `type` | `path_findNearestNode` filters on it; `race.c` tests type 4 |
| `param` | `race.c` orders race nodes by it and tests values 5-9 |

`unk2` is kept in `D_80087294` and not read elsewhere. Files are padded to 8 bytes with zeros (checked,
counted as padding). The decoder lists each linked pair once as an edge and counts one-way links.

## Views and exports

Top-down plot (X right, Z down) of the nodes coloured by layer, with the links; the node table. Exports:
JSON, CSV, OBJ (vertices + line elements for the links).

## Versions

US, EU and debug: 33 graphs; ECTS: 25 (its bank 0x1B). All decode with full coverage. On every ROM the
graph of LEVEL_W2_MACHINEGUNNEST has a node whose five links are 0xFD, past the last node; the decoder
reports this as a warning (`badLinks`).

## Open questions

- `unk2`: 0 in all graphs but one (61). Meaning unknown.
- `type` and `param` values (type 0, 1, 2, 4, 5, 6, 7; param mostly 0) are named only by their uses
  above.
- The 0xFD links of the machine-gun-nest graph: `path_search` would read past the node array. That level
  may never call it.
