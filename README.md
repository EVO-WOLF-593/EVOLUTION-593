# EVOLUTION-593

Mod gratuito y de código abierto que crea fotogramas intermedios dentro del juego, para que se vea más fluido en
tarjetas NVIDIA, AMD e Intel\*. También sirve para usar DLSS, FSR o XeSS y para suavizar los bordes.

*Free, open source frame generation mod for Windows games. [English summary below](#english).*

> **Versión de pruebas.** Solo para juegos de **un jugador**. No lo uses en juegos en línea ni con antitrampas: te
> pueden expulsar la cuenta.

## Descargar e instalar

1. Baja el `.zip` de la página de **[Releases](../../releases)** (no el botón verde *Code*, que es el código).
2. Descomprímelo entero.
3. Cierra el juego y abre `INSTALAR-EVOLUTION-593.exe`. Escribe el nombre del juego y elígelo, o busca tú la carpeta.
4. El instalador mira qué tipo de juego es y copia solo lo que hace falta.
5. Haz lo que te diga, abre el juego y pulsa **Insert** para ver el menú.

Para quitarlo, abre `evolution-593-desinstalar.exe` en la carpeta del juego. Se quita todo, también ReShade
si lo pusiste desde el mod, y se devuelven los archivos de antes.

Windows puede avisar de que no conoce el programa, porque no está firmado. Descárgalo solo de esta página.

## Qué hace

- **Dos generadores de fotogramas propios**: A, en X2, X3 y X4, y B, con red neuronal, en X2. Y un modo que completa
  solo hasta 60 para la tele.
- **Suavizador** de bordes con nitidez ajustable (tecla Supr).
- **DLSS, FSR y XeSS**, a elegir desde el menú.
- **ReShade** desde el menú: efectos, ajustes y presets.
- **Neural Rendering** en tarjetas NVIDIA RTX, con el archivo `nvngx_dlssnr.dll` que pongas tú: es de NVIDIA y no va
  en la descarga. Para Radeon se está preparando y todavía no se publica.
- **Modo sin escalador**, para juegos que no traen ninguno de los tres.
- Menú en español e inglés.

## Qué está probado

| | Estado |
|---|---|
| NVIDIA (RTX) | Es donde se ha hecho y probado |
| AMD Radeon | En pruebas. Funciona en una RX 7600 XT, con avisos de retraso y estelas a pocos fotogramas |
| Neural Rendering en Radeon | Todavía no se publica |
| Intel Arc \* | **Sin probar.** Está hecho para que funcione, pero nadie lo ha confirmado |
| DirectX 12 con DLSS, FSR o XeSS | Sí |
| DirectX 11 y Vulkan con DLSS, FSR o XeSS | En pruebas |
| Juegos sin escalador (DirectX 11 y 12) | En pruebas |
| Juegos de 32 bits | No valen |

**Consejo:** generar fotogramas no quita el retraso de los mandos. Va mejor cuando el juego ya da 60 fotogramas reales.
Por debajo de 40 es normal notar retraso y estelas.

## Contar un fallo

Abre un aviso en **[Issues](../../issues/new/choose)**. El formulario te pide el juego, la tarjeta gráfica y los hercios
del monitor: sin eso casi nunca se puede arreglar. Los avisos **no** deben enviarse a OptiScaler.

## Privacidad

El mod no envía datos. Solo se conecta a internet si tú lo pides: para bajar efectos de ReShade desde el menú, o MFG
Unlocker en los juegos sin escalador.

## Compilar

Hacen falta Visual Studio 2022 (o sus Build Tools) con C++ para escritorio, y git.

```powershell
git clone --recurse-submodules <la dirección de este repositorio>
```

Las cabeceras del SDK de DLSS son de NVIDIA y **no están en este repositorio**. Bájalas de su página (al hacerlo aceptas
su licencia); tiene que ser la etiqueta `v310.1.0`:

```powershell
git clone --depth 1 --branch v310.1.0 --filter=blob:none --sparse https://github.com/NVIDIA/DLSS.git external\nvidia_dlss_sdk
git -C external\nvidia_dlss_sdk sparse-checkout set include
```

Y para construir el mod, el instalador y el paquete, que queda en `x64\paquete`:

```powershell
powershell -ExecutionPolicy Bypass -File crear_paquete.ps1
```

## Licencia y créditos

EVOLUTION-593 es una modificación de **[OptiScaler](https://github.com/optiscaler/OptiScaler)**. No es una versión oficial
suya, ni está afiliada con sus autores, ni con AMD, Intel o NVIDIA.

Se distribuye con la licencia [GNU GPL v3.0](LICENSE), sin garantía. Puedes usarlo, cambiarlo y compartirlo; si repartes
una versión tuya, tienes que publicar también su código, conservar los créditos y decir que la has cambiado. Por favor,
ponle otro nombre para que nadie la confunda con esta.

Quién hizo cada cosa: [CREDITS.md](CREDITS.md). Bibliotecas: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## English

EVOLUTION-593 is a free frame generation mod for Windows games, with its own frame generator (X2, X3, X4), an edge
smoother and DLSS, FSR and XeSS selection. It is a modified version of OptiScaler, under the GPL-3.0, and is not
affiliated with that project.

- **Install:** download the zip from [Releases](../../releases), extract it all, close the game, run
  `INSTALAR-EVOLUTION-593.exe` and type the name of the game or pick its folder. The installer and the menu are in English and
  Spanish. In the game, press **Insert**.
- **Status:** early test version. Built and tested on NVIDIA RTX; being tested on AMD Radeon; **not tested on Intel**.
- **Single player games only.** Never use it in online games or with anti-cheat.
- **Problems:** please open an [issue](../../issues/new/choose), in English or Spanish.
