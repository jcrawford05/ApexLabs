# Formula car 3D assets

The Car Setup viewport loads `apex_formula_car.glb` (binary glTF).

It is generated, not hand-modelled. To change the car, edit and re-run:

```sh
python3 desktop/tools/generate_formula_car.py
```

The script has no dependencies and documents the node-naming contract that
`desktop/src/viewport3d.cpp` relies on (wing pivots, wheel assemblies, tyre
compound bands, suspension links, camera focus targets).

`apex_viewport_test.glb` is the original placeholder model and is no longer
loaded by the app.
