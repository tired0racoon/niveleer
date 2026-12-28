# Purchased parts

The **Parts** package (`libs/generators/parts`, plugin `org.modeler.parts`) adds
standard parts you buy rather than print, as real solid bodies. They let you check
fits and clearances, see the whole assembly, and list what to buy (bill of
materials).

Every part is a history feature with a command in the **Parts** toolbar group.
Pick a flat face first: the part is seated on it at the face centre (click or drag
on the face to move it, *Rotation* turns it, *More copies* adds the same part at
more points, *Turn over* flips it). Without a face the part stands on the XY plane.

| Command | Feature type | Key params | Seating on the face |
|---|---|---|---|
| Screw | `part_screw` | `size` M2–M12, `head` socket / button / countersunk / hex, `length`, `thread` (cosmetic grooves, off) | head on the face, shank into the part; countersunk head flush |
| Nut | `part_nut` | `size`, `style` hex / thin / nyloc | rests on the face |
| Washer | `part_washer` | `size` | rests on the face |
| Heat-Set Insert | `part_insert` | `size` M2–M5 | sunk flush (fits an *Insert Hole*) |
| Ball Bearing | `part_bearing` | `bearing` (the bearing table of *Bearing Pocket*) | sunk (fits a *Bearing Pocket* at the same point) |
| Linear Bearing | `part_linear_bearing` | `size` = shaft 8 / 10 / 12 mm | sunk |
| T-Slot Profile | `part_profile` | `size` 20x20 / 20x40 / 30x30 / 40x40, `length`, `orientation` along / up | lying along the face x axis, or standing |
| Stepper Motor | `part_stepper` | `frame` 42 / 56, `bodyLength`, `shaftLength` (empty: stock) | flange on the face, shaft through it |
| Timing Pulley | `part_pulley` | `teeth` 16 / 20, `bore` 5 / 8 (2 mm pitch, 6 mm belt) | hub on the face |
| Corner Bracket | `part_corner_bracket` | `size` 20 / 30 / 40 (profile series) | base leg on the face |
| Linear Rail | `part_rail` | `size` 9 / 12 / 15, `length`, `carriageOffset` | rail along the face x axis; the carriage is a second body |

**Into a hole.** Pick the round wall of a hole (or a round edge of it) instead of a
flat face: a screw, nut, washer, insert or bearing goes in coaxially. A screw head
rests on the counterbore floor (or the face), a countersunk head and an insert lie
flush, a nut drops into its nut trap, a bearing into its pocket. Sizes left on
*Match the hole* (`auto`) take the size that fits the hole; the command fills the
size in when it starts from a picked hole (`prefill()`).

Bodies are named for the parts list, for example "M3×10 socket head cap screw",
"608 ball bearing (8×22×7)", "T-slot profile 20×20, slot 6, 300 mm".

## Sizes

- Screws, nuts and washers: nominal and maximum dimensions of ISO 4762 (socket head
  cap), ISO 7380 (button head, M3–M12), ISO 10642 (countersunk socket, M3–M12),
  ISO 4017 (hex head), ISO 4032 (hex nut), ISO 4035 (thin nut), ISO 10511 (nylon-insert
  lock nut, M3–M12) and ISO 7089 (plain washer). A length outside the stock series
  gives a warning, not an error.
- Heat-set inserts: the lengths of the *Insert Hole* table, typical knurl diameters.
- Ball and linear bearings: the shared table of *Bearing Pocket* (ISO 15 dimension
  series for the numbered sizes).
- T-slot profiles, stepper motors and miniature rails: nominal public sizes of these
  generic components (outer section, slot opening, centre bore; frame, hole square,
  pilot, shaft; rail section, hole pitch, carriage size). The cross-sections are
  simplified and drawn by the project.

The shapes are simplified on purpose (plain shank, rings, shells) so that an
assembly with many parts stays fast.

## Bill of materials

`modeler/generators/parts.h` gives each feature's line for a parts list:

```cpp
std::optional<PartInfo> describe(const std::string& type, const nlohmann::json& params);
bool isPartType(const std::string& type);
```

`PartInfo` carries the English `name`, the `standard` ("ISO 4762" or empty), the
`size` ("M3×10", "608", "20×20×300") and the `quantity` (1 + the extra copies).
The body name of a part is the same `name`. A linear rail is one line (rail with
carriage). `describe(type, params, state)` also resolves sizes left on `auto` from
the picked hole; without the model they are the default size. Lengths written as expressions that need document parameters fall back
to the defaults in `describe()`.
