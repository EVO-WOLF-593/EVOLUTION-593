# Créditos

EVOLUTION-593 es una modificación de **OptiScaler** y usa el trabajo de más personas. Sin ellas no existiría.

## OptiScaler, la base

- Repositorio: <https://github.com/optiscaler/OptiScaler>
- Punto de partida: `a1e0e19335c1da2366d12ee2fdb9276daec7d080`, 25 de noviembre de 2026
- Licencia: GNU General Public License v3.0 ([LICENSE](LICENSE))

Autores, tal como aparecen en su historial, con su número de cambios:

cdozdil (3393), FakeMichau (1037), TheRazerMD (267), Michał Lewandowski (79), nitec (36), cdozdila (36),
Michael Robles (17), Maple (16), PotatoOfDoom (9), Cetin Ozdil (9), Zach Hembree (6), Astyyyyy (5), LorenzoKy (4),
cetin.ozdil (3), Asty (3), wilsjo2 (2), realdody (2), Kurt Himebauch (2), Florian RICHER (2), Adrian Thiele (2),
xHybred (1), williamstosh (1), levzzz (1), kedaitinh12 (1), kebas (1), imapotatook (1), gnusenpai (1),
felipegakkeku (1), YiBoF (1), Le Vagabond (1), Abyss (1).

Agradecimientos de los propios autores de OptiScaler, que se conservan: PotatoOfDoom por CyberFSR2; Artur Graniszewski
por DLSS Enabler; LukeFZ y Nukem por sus mods; FakeMichau, QM y TheRazerMD por las pruebas y el apoyo; Cryio, krispy,
krisshietala, Lordubuntu, scz y Veeqo por la lista de compatibilidad; y la comunidad de DLSS2FSR.

La documentación original de OptiScaler está en [su página](https://github.com/optiscaler/OptiScaler/wiki) y en su repositorio.

## Neural Rendering

- **wilsjo2**: los parámetros del modelo y la conversión de color para NVIDIA, de
  <https://github.com/wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass> v0.10.3.3 (GPL-3.0).
- **janblade**: la reutilización del detalle entre fotogramas y la idea del estabilizador, de
  <https://github.com/janblade/OptiScaler-F5-DLSSNR-Multipass> (GPL-3.0). El estabilizador sigue también la idea de
  **mattjaas** (GPL-3.0).
- **mochizuki0323**: DLSSNR-AMD, Neural Rendering en Radeon, <https://gitlab.com/mochizuki0323/DLSSNR-AMD> (MIT).

## Otras personas

- **dashdogy** (Michael Robles): arreglos de DirectX 11 y la entrada de fotogramas por complemento, y **MFG Unlocker**,
  <https://github.com/dashdogy/MFG-Unlocker> (MIT), que busca la profundidad y el movimiento en los juegos sin
  escalador. No va incluido: el instalador lo descarga de su página si hace falta.
- **AMD**: FidelityFX, la presentación de los fotogramas y FSR.
- **crosire** (Patrick Mours): ReShade, <https://github.com/crosire/reshade> (BSD de 3 cláusulas). El mod usa sus
  cabeceras para complementos. ReShade no va incluido: se descarga de <https://reshade.me> si lo pides en el menú.
- **Font Diner**: Permanent Marker, la letra a mano del menú y del instalador (Apache 2.0).

## Gracias a ILION

La versión 0.1.0 partía de **ILION**, de **ENE4S**, <https://github.com/ENE4S/Optiscaler-ILION> (GPL-3.0). Desde la 0.2.0
el mod parte del OptiScaler original y ya no lleva su código, pero con ILION empezó todo esto. Gracias.

## EVOLUTION-593

- Modificaciones hechas desde el **21 de diciembre de 2026**, con la asistencia de Claude (Anthropic). GPL-3.0.
- Añadido: los generadores de fotogramas A y B (`OptiScaler/shaders/evo_fg`, `OptiScaler/framegen`), el suavizador
  (`OptiScaler/shaders/evo_smooth`), el puente de Vulkan (`OptiScaler/with_dx12/EvoVkBridge`), los mandos de ReShade
  (`OptiScaler/misc/EvoReShade`), el menú (`OptiScaler/menu/mesa`) y el instalador
  (`OptiScaler/misc/renegado/instalador`).

Las bibliotecas de terceros y sus licencias están en [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
