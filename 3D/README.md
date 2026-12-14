# 3D Printed Parts

The case for the NavBridge CM4, with a choice of two covers, and the housing that holds the car's navigation plug on CN4. The case parts are STEP files: PrusaSlicer, Bambu Studio and OrcaSlicer open them directly, and a CAD program can change them. The connector housing is in STL files.

| Part | File | Size (mm) |
|---|---|---|
| Case base | [CM5_NavBridge_Case_base.step](CM5_NavBridge_Case_base.step) | 125 × 105 × 22 |
| Cover with an opening for a heatsink | [CM5_NavBridge_Case_cover_heatsink.step](CM5_NavBridge_Case_cover_heatsink.step) | 125 × 105 × 5.6 |
| Cover with vents | [CM5_NavBridge_Case_cover_vents.step](CM5_NavBridge_Case_cover_vents.step) | 125 × 105 × 5.6 |
| Connector housing, part 1 | [BMW_NAV_Blue_Connector_part_1.stl](BMW_NAV_Blue_Connector_part_1.stl) | 37 × 16 × 27 |
| Connector housing, part 2 | [BMW_NAV_Blue_Connector_part_2.stl](BMW_NAV_Blue_Connector_part_2.stl) | 37 × 4 × 27 |

Print the base and one of the two covers.

The connector housing goes around CN4, the 2 × 9 pin header that takes the car's blue X1313 plug, and holds the plug in place (see [Install in the car](../documentation/nav-cable.md#install-in-the-car)). CN4 is the same as on the [CM5 NavBridge](https://github.com/DrZedEau/CM5_NavBridge), and so are the housing's two files.

The board is 100 × 100 × 1.6 mm, with 4 × M2.5 mounting holes at the corners, 3 mm from each edge. The KiCad project in [hardware/](../hardware/) can export a STEP model of the assembled board.

## License

CERN-OHL-S-2.0, see [LICENSE](../LICENSE).
