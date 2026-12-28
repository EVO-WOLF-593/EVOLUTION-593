# Créditos

EVOLUTION-593 es una modificación de otros programas libres. Sin el trabajo de estas personas no existiría.

## OptiScaler

- Repositorio: <https://github.com/optiscaler/OptiScaler>
- Punto de partida: `f6f75ddf0118ac45f447e2babbe18dbda3451edd`, 9 de octubre de 2026
- Licencia: GNU General Public License v3.0 ([LICENSE](LICENSE))

Autores, tal como aparecen en su historial, con su número de cambios:

cdozdil (3216), FakeMichau (887), TheRazerMD (241), Michał Lewandowski (78), cdozdila (36), nitec (36), Maple (16),
Cetin Ozdil (9), PotatoOfDoom (9), Zach Hembree (6), Astyyyyy (5), cetin.ozdil (3), Adrian Thiele (2), Asty (2),
Florian RICHER (2), Kurt Himebauch (2), realdody (2), wilsjo2 (2), Abyss (1), YiBoF (1), gnusenpai (1),
imapotatook (1), kebas (1), levzzz (1), xHybred (1).

Agradecimientos de los propios autores de OptiScaler, que se conservan: PotatoOfDoom por CyberFSR2; Artur Graniszewski
por DLSS Enabler; LukeFZ y Nukem por sus mods; FakeMichau, QM y TheRazerMD por las pruebas y el apoyo; Cryio, krispy,
krisshietala, Lordubuntu, scz y Veeqo por la lista de compatibilidad; y la comunidad de DLSS2FSR.

## ILION

- Repositorio: <https://github.com/ENE4S/Optiscaler-ILION>, versión 1.5.2
- Autor: **ENE4S**, octubre a diciembre de 2026. GPL-3.0, con la asistencia de Claude (Anthropic).

EVOLUTION-593 parte de esa versión. Muchos archivos conservan `Ilion` en su nombre porque son obra suya.

## EVOLUTION-593

- Modificaciones hechas desde el **21 de diciembre de 2026**, con la asistencia de Claude (Anthropic). GPL-3.0.
- Añadido: generador de fotogramas propio (`OptiScaler/shaders/evo_fg`, `OptiScaler/framegen`), suavizador
  (`OptiScaler/shaders/evo_smooth`), instalador (`OptiScaler/misc/renegado/instalador`) y el diseño del menú.
- Quitado de ILION: noticias, comunidad en línea, perfiles, aviso de actualizaciones, ajuste de GPU para AMD y los
  menús en portugués y ruso.

## Otras personas

- **dashdogy**: arreglos de DirectX 11 y la entrada de fotogramas por complemento (`inputs/FG/Plugin_Inputs`,
  `plugin_sdk`), de <https://github.com/dashdogy/OptiScaler> (GPL-3.0), y **MFG Unlocker**,
  <https://github.com/dashdogy/MFG-Unlocker> (MIT), que busca la profundidad y el movimiento en los juegos sin
  escalador. No va incluido: el instalador lo descarga de su página si hace falta.
- **mochizuki0323**: DLSSNR-AMD, <https://gitlab.com/mochizuki0323/DLSSNR-AMD> (MIT), Neural Rendering en Radeon.

Las bibliotecas de terceros y sus licencias están en [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
