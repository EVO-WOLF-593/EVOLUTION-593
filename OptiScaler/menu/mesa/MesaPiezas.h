#pragma once

// EVOLUTION-593: made by desarrollo/diseno/piezas.py. Where each piece is in mesa.png, where its (0,0) is in the design's own
// units, and how many pixels a unit takes
namespace EvoMesa
{
struct Piece
{
    float x, y, w, h, ax, ay, k;
};
namespace Pieces
{
inline constexpr Piece Acero { 0.f, 0.f, 1024.f, 600.f, 0.f, 0.f, 1.f };
inline constexpr Piece Caqui { 1026.f, 0.f, 330.f, 404.f, 0.f, 0.f, 1.f };
inline constexpr Piece Meter { 1358.f, 0.f, 468.f, 480.f, 156.f, 154.f, 1.5f };
inline constexpr Piece MeterCover { 0.f, 602.f, 408.f, 408.f, 136.f, 136.f, 1.5f };
inline constexpr Piece Plate104 { 410.f, 602.f, 339.f, 348.f, 113.f, 113.f, 1.5f };
inline constexpr Piece Plate74 { 751.f, 602.f, 249.f, 258.f, 83.f, 83.f, 1.5f };
inline constexpr Piece Knob { 1002.f, 602.f, 183.f, 195.f, 61.f, 59.f, 1.5f };
inline constexpr Piece Tape0 { 1187.f, 602.f, 378.f, 96.f, 6.f, 6.f, 1.5f };
inline constexpr Piece Tape1 { 1567.f, 602.f, 378.f, 96.f, 6.f, 6.f, 1.5f };
inline constexpr Piece Tape2 { 0.f, 1012.f, 378.f, 96.f, 6.f, 6.f, 1.5f };
inline constexpr Piece Paper { 380.f, 1012.f, 312.f, 54.f, 4.f, 4.f, 1.5f };
inline constexpr Piece JewelOn { 694.f, 1012.f, 126.f, 126.f, 42.f, 42.f, 1.5f };
inline constexpr Piece JewelOff { 822.f, 1012.f, 78.f, 81.f, 26.f, 26.f, 1.5f };
inline constexpr Piece SwitchOn { 902.f, 1012.f, 75.f, 126.f, 25.f, 42.f, 1.5f };
inline constexpr Piece SwitchOff { 979.f, 1012.f, 75.f, 126.f, 25.f, 42.f, 1.5f };
inline constexpr Piece ButtonOn { 1056.f, 1012.f, 270.f, 153.f, 30.f, 30.f, 1.5f };
inline constexpr Piece Button { 1328.f, 1012.f, 198.f, 81.f, 6.f, 6.f, 1.5f };
inline constexpr Piece ButtonDead { 1528.f, 1012.f, 198.f, 81.f, 6.f, 6.f, 1.5f };
inline constexpr Piece Fader { 1728.f, 1012.f, 126.f, 108.f, 42.f, 34.f, 1.5f };
inline constexpr Piece Screw { 1856.f, 1012.f, 42.f, 45.f, 14.f, 14.f, 1.5f };
inline constexpr Piece Drip { 1900.f, 1012.f, 42.f, 210.f, 14.f, 8.f, 1.5f };
inline constexpr Piece LedOn { 1944.f, 1012.f, 54.f, 57.f, 18.f, 19.f, 1.5f };
inline constexpr Piece LedOff { 2000.f, 1012.f, 27.f, 29.f, 9.f, 9.5f, 1.5f };
} // namespace Pieces
} // namespace EvoMesa
