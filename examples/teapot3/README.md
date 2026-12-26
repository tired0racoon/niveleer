# Detailed teapot

The most detailed of the three teapots: a spline profile, a lofted spout cut through
the wall, a swept handle, a shelled body, fillets and a lid with a 0.2 mm gap. It is a
benchmark for what Niveleer can model. The model is driven by one parameter, `wall`.

| File | What it is |
| --- | --- |
| `teapot3.mdl` | The design: 32 features and 12 sketches, editable |
| `teapot3-pot.step`, `teapot3-lid.step` | Exact geometry for other CAD systems |
| `teapot3-render.png` | A picture made in render mode |
| `01-…13-*.png` | Key frames |

To rebuild everything, run `niveleer --demo-teapot3 <folder>` (the code is in
`app/src/demo_teapot3.cpp`). The demo adds the features through the same path as the
command panel and recomputes the model after each step, so the result is an ordinary
parametric design. It also writes the recording (`teapot3.mp4`), the STL meshes and a
log of the steps; those are not kept in the repository.

A step-by-step analysis, and the list of gaps this model revealed, is in
[docs/teapot3.ru.md](../../docs/teapot3.ru.md) (in Russian).
