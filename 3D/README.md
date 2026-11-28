# 3D Printed Parts

The case for the NavBridge CM4, and the housing that holds the car's navigation plug on CN4. The STL files are for printing. The case also has STEP models, for changing it in a CAD program.

| Part | Files | Size (mm) |
|---|---|---|
| Case base | [NavBridge_CM4_Case_base.stl](NavBridge_CM4_Case_base.stl), [NavBridge_CM4_Case_base.step](NavBridge_CM4_Case_base.step) | 125 × 105 × 22 |
| Case cover | [NavBridge_CM4_Case_cover.stl](NavBridge_CM4_Case_cover.stl), [NavBridge_CM4_Case_cover.step](NavBridge_CM4_Case_cover.step) | 125 × 105 × 5.6 |
| Connector housing, part 1 | [BMW_NAV_Blue_Connector_part_1.stl](BMW_NAV_Blue_Connector_part_1.stl) | 37 × 16 × 27 |
| Connector housing, part 2 | [BMW_NAV_Blue_Connector_part_2.stl](BMW_NAV_Blue_Connector_part_2.stl) | 37 × 4 × 27 |

The connector housing goes around CN4, the 2 × 9 pin header that takes the car's blue X1313 plug, and holds the plug in place (see [Install in the car](../documentation/NAV_CABLE.md#install-in-the-car)). CN4 is the same as on the [CM5 NavBridge](https://github.com/DrZedEau/CM5_NavBridge), and so are the housing's two files.

The board is 100 × 100 × 1.6 mm, with 4 × M2.5 mounting holes at the corners, 3 mm from each edge. The KiCad project in [hardware/](../hardware/) can export a STEP model of the assembled board.

## License

CERN-OHL-S-2.0, see [LICENSE](../LICENSE).
