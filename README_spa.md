<!-- =============================================================================
HYDRA-UMC - Universal Machines Controller: board design, bootloaders and the SPI bridge
Copyright (C) JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
GPL-3.0-or-later - see LICENSE
============================================================================= -->

<p align="center">
  <img src="images/HYDRA_UMC_BANNER.svg" alt="HYDRA-UMC banner" width="100%">
</p>

# 🚀 HYDRA-UMC

<p align="center"><a href="README.md">🇺🇸 English</a> | 🇪🇸 <b>Español</b> | <a href="README_fra.md">🇫🇷 Français</a> | <a href="README_ita.md">🇮🇹 Italiano</a> | <a href="README_deu.md">🇩🇪 Deutsch</a> | <a href="README_zho.md">🇨🇳 简体中文</a> | <a href="README_jpn.md">🇯🇵 日本語</a> | <a href="README_por.md">🇵🇹 Português</a></p>

### 🤖 La Plataforma Definitiva de Micro-Fábrica de Doble Núcleo y Controlador Multi-Robot (V1.0 - Host NVIDIA Jetson Orin NX de 16 GB con Acelerador de IA Hailo-8 y Hubs USB 3.0 para Cámaras)

<p align="center">
  <img src="https://img.shields.io/badge/License-GPL%203.0--or--later-blue.svg" alt="GPL 3.0 or later">
  <img src="https://img.shields.io/badge/Hardware-CERN%20OHL--S-orange.svg" alt="Hardware">
  <img src="https://img.shields.io/badge/Language-C11-00599C.svg" alt="Language">
  <img src="https://img.shields.io/badge/Platform-STM32H757-003551.svg" alt="Platform">
  <img src="https://img.shields.io/badge/Tests-1793%20passing-2ea44f.svg" alt="Tests">
  <img src="https://img.shields.io/badge/Version-0.3.8-0f6cbd.svg" alt="Version">
  <img src="https://img.shields.io/badge/Maturity-scaffolding-FFB020.svg" alt="Maturity">
</p>

---

> **Estado de seguridad física y de ciberseguridad:** este ecosistema no es un sistema de seguridad certificado. Todavía no existe una ruta de E-STOP por hardware, ni límites ni enclavamientos aplicados por el firmware; los comandos de movimiento solo han movido máquinas reales en una impresora 3D y en una máquina de pick and place (no en una CNC ni en un láser), y ninguna parada de aquí es una función de seguridad; las imágenes de firmware se comprueban con CRC-32 y una firma Ed25519, y una compilación de versión rechaza las claves de desarrollo publicadas (los cargadores de URTC detrás del relé ya no usan una clave compartida: la placa principal verifica un registro Ed25519 contra una tabla de claves públicas, y una placa de expansión instala una imagen solo cuando la placa principal le ha confirmado esa imagen exacta); TLS y TLS mutuo son opcionales y están desactivados por defecto; aún no se ha poblado ni probado ninguna placa propia. Lee la [línea base de seguridad](https://github.com/JuanenRac/HYDRA-UMC-DOCS/blob/main/docs/SECURITY_BASELINE.md) y el [modelo de amenazas](https://github.com/JuanenRac/HYDRA-UMC-DOCS/blob/main/docs/THREAT_MODEL.md) antes de fiarte de cualquier afirmación de aquí para la seguridad de una persona.

> HYDRA-UMC se diseña pensando en la seguridad funcional, pero no está certificado conforme a ISO 13849-1 ni a ninguna otra norma de seguridad funcional, y no se debe confiar en ninguna de sus funciones de parada o de protección como función de seguridad certificada.

> **Registro de banco:** el responsable ha probado este proyecto en su banco con hardware real; los detalles del montaje no se publican. No es una validación de la placa propia de este diseño, que todavía no se ha montado, ni una certificación.

---

## 📋 De un vistazo

| | |
|---|---|
| Versión | `0.3.8` |
| Madurez | Andamiaje |
| Tests | 1793 (`python -m unittest discover -s tests -p 'test_*.py'`) |
| Tecnología | STM32H757 (dual-core) / STM32G474 / FreeRTOS (AMP) / FDCAN in classic mode with no FD frames / SWD/JTAG |
| Destino | Una placa con microcontrolador (el firmware); se compila en un PC |
| En hardware real | Ejecutado en un banco de pruebas: la comprobación de honestidad de este README dice qué partes funcionaron en hardware real |

**Ir a:** [Resumen](#-resumen) · [Arquitectura](#-arquitectura) · [Funciones](#-funciones) · [Seguridad y protección](#-seguridad-y-protección) · [Interfaces](#-interfaces) · [Configuración](#-configuración) · [Inicio rápido](#-inicio-rápido) · [Pruebas](#-pruebas) · [Resolución de problemas](#-resolución-de-problemas) · [Estructura del repositorio](#-estructura-del-repositorio) · [Proyectos relacionados](#-proyectos-relacionados)

## 🚦 Estado del proyecto

Cada línea es una parte de este repositorio y la luz dice hasta dónde llega hoy. Se escribe con lo que el repositorio puede demostrar (pruebas, compilaciones, ejecuciones), no con lo previsto.

🟢 Hecho y verificado · 🟡 Funciona, con límites conocidos · 🟠 Hecho a medias o sin verificar · 🔴 Sin hacer o sin funcionar

| Área | Estado | Qué significa aquí |
|---|---|---|
| Software | 🟠 | Solo estructura y primeras piezas; falta la mayor parte del trabajo |
| Pruebas | 🟡 | 1793 pruebas automáticas, ejecutadas en cada cambio |
| Hardware real | 🟡 | Ejecutado en un banco de pruebas: la comprobación de honestidad de este README dice qué partes funcionaron en hardware real |
| Documentación | 🟡 | README en ocho idiomas, comprobado contra el manifiesto en cada cambio |

## 🎯 Resumen

**HYDRA-UMC** (Universal Machines Controller) es una plataforma de control distribuido y una arquitectura HMI, todavía en una fase temprana del firmware, diseñadas para robótica celular multi-eje, micro-fábricas, fabricación automatizada y orquestación compleja de cabezales de herramienta.

Diseñada como una **Arquitectura Heterogénea de Host + Co-Procesador de Tiempo Real**, HYDRA-UMC pretende desacoplar el renderizado de interfaz de usuario de alto nivel, la visión por computador, la inferencia de IA y la conectividad en la nube, de la generación de pasos en tiempo real, la gestión del bus de campo y la actuación de la electrónica de potencia (previsto: la generación de pasos y la actuación todavía no están escritas).

> **Hardware objetivo:** la placa de producción es un STM32H757 (el maestro SPI del enlace) con una NVIDIA Jetson Orin NX de 16 GB como host; la Raspberry Pi Compute Module 5 queda como banco piloto de desarrollo. En la placa base del Jetson el Hailo-8 va en una ranura M.2 PCIe x4 junto a una ranura NVMe y otra Wi-Fi/Bluetooth, y no hay Hailo-10H. Nada de esto ha funcionado en una placa. El diagrama de bloques y la lista de funciones de abajo dibujan esa placa base objetivo; es un diseño, no una placa construida.

> **Plataformas:** los perfiles de plataforma (`cm5`, `jetson_orin_nx`, `h745_current`, `h757_target`) están pensados para ser configurables, con la Jetson como host principal y Linux (JetPack o Debian) como sistema. El conector de la placa base está pensado para admitir más adelante otros módulos de cómputo de 260 pines (un módulo Rockchip RK3588 y una tarjeta adaptadora para la CM5 que aún hay que diseñar); esos módulos y sus sucesores son candidatos, no un compromiso.

> **Estado del diseño:** las secciones siguientes describen el diseño previsto de la placa y de su firmware. Lo que existe hoy se limita a los bootloaders, las aplicaciones de comunicación del CM4 y del G474 y el puente SPI del lado del CM5 (véanse el recuadro *Estado de seguridad* cerca del final y la tabla de estado de `docs/architecture.md`). Siempre que una frase de abajo hable en presente de generación de movimiento, perfiles en S, bucles PID, enclavamientos de seguridad, un E-STOP, gestión de pérdida de alimentación, detección de objetos o cualquier otro comportamiento de la placa final, léela como previsto: nada de ello se ha ejecutado en una placa poblada.

### 🤖 Capacidades de la Micro-Fábrica (objetivos de diseño):
* 📡 **Red Multi-Robot Distribuida:** Previsto: coordinar hasta 8 módulos robóticos esclavos distribuidos (primero 3, 4, 5 y 6 ejes; escalable a 7, 8, 9 ejes y arquitecturas de robots duales en futuras versiones) conectados a través de un único bus físico CAN.
* 🧠 **Coprocesamiento Neuronal Embebido:** La NVIDIA Jetson Orin NX de 16 GB (hasta 100 TOPS, cifra de NVIDIA) ejecuta las cargas de visión e IA y maneja tres ranuras M.2 con sus propios carriles PCIe: un Hailo-8 (26 TOPS) en una ranura Key-M PCIe x4 para detección de objetos multiflujo YOLOv8/YOLO11 (previsto; aún no funciona ningún detector), inspección de defectos y alineación de fiduciales de PnP en todas las cámaras, una unidad NVMe y un módulo Wi-Fi/Bluetooth en una ranura Key-E. La variante Jetson no lleva Hailo-10H: el razonamiento local y la GenAI (modelos LLM/VLA cuantizados, previsto) se ejecutan en la propia Jetson, sin ida y vuelta a la nube.
* 🖥️ **Modo degradado (diseño):** la pantalla táctil DSI está pensada para colgar del STM32H757, que debe ejecutar la interfaz completa en pantalla, de modo que el H757 y la pantalla sigan funcionando (parada, estado, control) aunque la Jetson se bloquee; nada de esto está construido ni validado.
* 📐 **Etapa Local de 6 Ejes:** Generación directa de pulsos step/dir/enable para 6 ejes locales (X, Y1, Y2, Z, E0, E1) para necesidades auxiliares: robots adicionales, revólveres ATC (Cambiador Automático de Herramientas), sincronización de cintas transportadoras o pórticos de tablas XYZ.
* 🎯 **Integración con JuanenPNP y JuanenCNC:** Directamente compatible con sistemas de Pick-and-Place (estructuras de hardware LumenPNP) y unidades CNC equipadas con módulos de láser óptico de 10W para prototipado de PCB y colocación SMD.
* 👁️ **Matriz de Visión e Inspección Óctuple por Cámara:** Doble controlador USB 3.0 integrado que alimenta 8 puertos de cámara USB dedicados para alineación óptica pick-and-place con OpenCV en tiempo real, inspección térmica y monitorización remota de flujo de vídeo.
* ⚡ **Matriz de Actuación y Gestión Térmica:** Controla 16 canales industriales de MOSFET de lado bajo (8 válvulas electroneumáticas + 8 bombas de vacío/generadores venturi) y drivers de cama de alta corriente para soldadura por reflujo SMD o camas de impresión 3D.
* 🚜 **Plataformas Móviles JuanenBOT:** Arquitectura de comunicación escalable capaz de interconectar con plataformas de transporte de 4 ruedas de servicio pesado a 48V (chasis de 50x50x50 cm con ruedas omnidireccionales/mecanum para cargas de 100 kg).

## 🧩 Papel en HYDRA-UMC

**HYDRA-UMC** es el diseño del Universal Machines Controller: un host NVIDIA Jetson Orin NX de 16 GB, un controlador de tiempo real STM32H757 de doble núcleo que es el maestro SPI hacia el Jetson y hasta ocho Robot Controller Boards en un solo bus CAN, pensado para manejar celdas de robots y microfábricas. La Raspberry Pi Compute Module 5 queda como banco piloto de desarrollo. Lo que existe hoy son los tres cargadores de arranque (imágenes firmadas, antirretroceso), las aplicaciones de comunicación del núcleo del cerebro y de la G474 y el puente SPI escrito para el banco con la Compute Module 5, donde la placa sigue siendo esclava SPI; el papel de maestro hacia el Jetson, los periféricos nuevos del H757 y toda validación en hardware real siguen por hacer, y no se ha construido ninguna placa.

## 🏛️ Arquitectura

<p align="center">
  <img src="images/architecture.svg" alt="HYDRA-UMC architecture" width="100%">
</p>

<details>
<summary>Versión en texto del diagrama (Mermaid)</summary>

```mermaid
flowchart TB
    JETSON["<b>NVIDIA Jetson Orin NX de 16 GB (Host / Cerebro)</b><br/>Módulo en su zócalo SO-DIMM de la placa base<br/>Linux (JetPack / Debian)<br/>UI táctil de alto FPS (Qt6 / Flutter)<br/>Planificación de trayectoria, parseo de G-code e IA de Visión<br/>Servidor y servicios del ecosistema"]

    JETSON -- "PCIe x4 (ranura Key-M)" --> HAILO8["<b>Acelerador de IA Hailo-8 M.2</b><br/>26 TOPS - visión de alta velocidad"]
    JETSON -- "PCIe (ranura Key-M)" --> NVME["<b>SSD NVMe M.2</b><br/>Almacenamiento"]
    JETSON -- "PCIe + USB 2.0 (ranura Key-E)" --> WIFI["<b>Módulo M.2 Wi-Fi / Bluetooth</b>"]
    JETSON -- "USB 3.0 mediante hubs" --> HUBS["<b>Hubs USB 3.0</b><br/>8x puertos de cámara USB3<br/>(Cam 1-8)"]

    JETSON -- "Enlace SPI (el STM32H757 es el maestro)" --> MCU

    subgraph MCU["Co-Procesador de Tiempo Real STM32H757XIH6 (TFBGA240)"]
        direction LR
        CM7["<b>Cortex-M7 a 480 MHz</b><br/>Cinemática de curva en S<br/>Temporizadores por hardware<br/>Etapa local de 6 ejes"]
        CM4["<b>Cortex-M4 a 240 MHz</b><br/>Controlador FDCAN1<br/>Filtrado de sensores<br/>IPC entre núcleos"]
    end
    MEM["1 MB SRAM / 2 MB flash interna de doble banco<br/>Interfaz I2C4 dedicada a la F-RAM externa (FM24CL64B)"]
    MCU --- MEM
    MCU -- "Pantalla MIPI-DSI" --> DSIDISP["Pantalla táctil DSI<br/>interfaz completa ejecutada por el H757 (diseño)"]

    MCU -- "Bus FDCAN1 - STACK A" --> ROBOTS["Placas Robot Controller Board A1...A8<br/>(hasta 8 módulos esclavos)"]
```

```mermaid
flowchart LR
    FDCAN1["STM32H757<br/>Controlador FDCAN1"] --> XCVR["Transceptor<br/>TCAN1044"] --> BUS["Bus STACK A<br/>(Robots A1 - A8)"]
```

```mermaid
flowchart LR
    MCU["STM32H757<br/>FDCAN1 (STACK A)"] --> RCB["<b>Robot Controller Board</b><br/>x1 por robot, hasta 8<br/>6x STEP/DIR/EN, fines de carrera"]
    RCB -- CAN --> URTC["<b>Cabezal de Herramienta URTC</b><br/>+ placa de expansión opcional"]
    URTC -- CAN --> RCB
```

</details>

## 🖼️ Capturas de pantalla

Pantallas de la interfaz de la placa dibujadas en el PC por el renderizador de referencia (`tools/ui_render.py`) con datos de ejemplo: no son la salida del firmware ni la foto de una pantalla.

<p align="center">
  <img src="images/screenshots/ui_alarm_dashboard_en.png" alt="Panel principal con una alarma activa" width="100%">
</p>

<p align="center"><em>El panel de la interfaz de la placa en la escena de alarma: modo, bus de la pila, zonas de seguridad y el botón STOP siempre visible.</em></p>

<p align="center">
  <img src="images/screenshots/ui_normal_control_en.png" alt="Pantalla de control" width="100%">
</p>

<p align="center"><em>La pantalla de control con el movimiento manual armado: botones de ejes, la cuenta atrás del armado y la liberación de parada manteniendo pulsado.</em></p>

<p align="center">
  <img src="images/screenshots/ui_alarm_alarms_en.png" alt="Lista de alarmas" width="100%">
</p>

<p align="center"><em>La lista de alarmas, ordenada por gravedad, con su botón de reconocimiento.</em></p>

## ✨ Funciones

La especificación detallada del diseño (once subsistemas, del ordenador anfitrión a la cabeza de herramienta) es un documento aparte; cada línea de abajo abre su sección:

- [SUBSISTEMA DE COMPUTACIÓN HOST (HMI Y ALTO NIVEL)](docs/HARDWARE_SPECIFICATION_spa.md#2--subsistema-de-computación-host-hmi-y-alto-nivel)
- [SUBSISTEMA ACELERADOR DE IA POR PCIE (NPU DOBLE HAILO-8 + HAILO-10)](docs/HARDWARE_SPECIFICATION_spa.md#3--subsistema-acelerador-de-ia-por-pcie-npu-doble-hailo-8--hailo-10)
- [SUBSISTEMA DE VISIÓN DOBLE USB 3.0 (8x PUERTOS DE CÁMARA)](docs/HARDWARE_SPECIFICATION_spa.md#4--subsistema-de-visión-doble-usb-30-8x-puertos-de-cámara)
- [SUBSISTEMA DE COPROCESAMIENTO EN TIEMPO REAL (DISEÑO)](docs/HARDWARE_SPECIFICATION_spa.md#5--subsistema-de-coprocesamiento-en-tiempo-real-diseño)
- [COMUNICACIÓN DE BUS DE CAMPO DISTRIBUIDO (UN ÚNICO BUS CAN; PERIFÉRICO FDCAN EN MODO CLÁSICO)](docs/HARDWARE_SPECIFICATION_spa.md#6--comunicación-de-bus-de-campo-distribuido-un-único-bus-can-periférico-fdcan-en-modo-clásico)
- [MEMORIA NO VOLÁTIL ULTRA-RÁPIDA (SPI FRAM)](docs/HARDWARE_SPECIFICATION_spa.md#7--memoria-no-volátil-ultra-rápida-spi-fram)
- [SUITE LOCAL DE MOVIMIENTO, ACTUACIÓN Y SENSORES](docs/HARDWARE_SPECIFICATION_spa.md#8--suite-local-de-movimiento-actuación-y-sensores)
- [DISTRIBUCIÓN Y REGULACIÓN DE POTENCIA](docs/HARDWARE_SPECIFICATION_spa.md#9--distribución-y-regulación-de-potencia)
- [COMUNICACIÓN ENTRE PROCESADORES (IPC)](docs/HARDWARE_SPECIFICATION_spa.md#10--comunicación-entre-procesadores-ipc)
- [ESPECIFICACIONES DE HARDWARE DE LA PCB DE 4 CAPAS](docs/HARDWARE_SPECIFICATION_spa.md#11--especificaciones-de-hardware-de-la-pcb-de-4-capas)
- [PLACAS ROBOT CONTROLLER BOARD Y CABEZAL DE HERRAMIENTA URTC (NIVEL DISTRIBUIDO)](docs/HARDWARE_SPECIFICATION_spa.md#12--placas-robot-controller-board-y-cabezal-de-herramienta-urtc-nivel-distribuido)

## 🔒 Seguridad y protección

| Amenaza | Defensa | Dónde |
|---|---|---|
| Una imagen de firmware falsa o editada | Una cabecera fija de 64 bytes (magia, versión, id de hardware, tamaño, palabras de vector, CRC-32) va seguida de la imagen y de una firma Ed25519 de 64 bytes sobre cabecera e imagen; el cargador comprueba primero la firma y no cree nada de la cabecera antes de que verifique | `image_header.h`, `tools/image_header.py` |
| Una imagen firmada antigua enviada de nuevo (retroceso) | Una imagen nueva debe ser estrictamente más nueva que la instalada (se comparan mayor, menor y parche); una más antigua solo se acepta con un token de bajada de versión, una firma Ed25519 sobre las versiones instalada y destino y el resumen de la imagen; el firmware no contiene ninguna constante que permita bajar de versión | `image_header.h`, `ImageHeader_CheckRollback` |
| Imágenes compiladas con las claves de desarrollo | Por defecto los cargadores confían en una clave de imagen de desarrollo cuya semilla privada está publicada en el repositorio, y la compilación avisa; con `HYDRA_UMC_RELEASE=1` se compilan con la tabla de confianza de `docs/image_trust.json` (solo claves públicas; `python tools/image_trust.py headers` escribe las cabeceras), que sigue cerrada hasta que la clave de firma de imágenes esté en ese fichero; la placa solo guarda claves públicas, la semilla privada queda con el dueño | `tools/build_firmware.py` |
| La aplicación leída de vuelta de un chip protegido | Con `HYDRA_READBACK_GATE=1` el bootloader no sirve la lectura de vuelta de la aplicación mientras la protección de lectura (RDP) está activa; el interruptor va apagado en una compilación tal como sale y espera su fila de banco | `docs/FIRMWARE_SWITCHES.md` |
| Un corte de corriente mientras el bootloader escribe sus metadatos | Con `HYDRA_META_AB=1` el registro de metadatos se guarda en dos sectores que se turnan, así que un corte en el cambio de sector conserva el contador de retroceso (la aplicación más larga pasa a ser de 256 KB); encendido en una compilación tal como sale (apagado solo en la variante de slot largo), y ninguna placa lo ha ejecutado aún | `docs/FIRMWARE_SWITCHES.md` |
| Una placa que se cuelga | El cargador de la G474 arma el perro guardián independiente (IWDG) como primerísima acción de `main()`, antes de `HAL_Init()`, así que un cuelgue durante el arranque reinicia el chip | `src/mcu_stm32g474/boot/bootloader_main.c` |
| El servicio HTTP local del puente SPI alcanzado por otra persona | Escucha en 127.0.0.1 por defecto, acepta un cuerpo de firmware de 4 MiB como máximo y no guarda ninguna clave de firma: la firma llega en la petición, hecha en la máquina que tiene la semilla privada; no tiene TLS ni inicio de sesión propio, así que quien le reenvíe debe decidir quién puede flashear | `src/cm5_host/spi_bridge/spi_bridge/http_service.py` |

**Lo que hoy nunca hace:** dar una parada de emergencia, límites por software, enclavamientos, el volcado a FRAM al perder la alimentación ni ninguna orden de movimiento; no se afirma Secure Boot ni protección de lectura de la flash. Hay una trama de parada por software en el bus de la pila, escrita y probada en el host (`docs/ESTOP_CAN.md`); nunca se ha ejecutado en una placa y no sustituye a una parada de emergencia por hardware. Lee el recuadro de seguridad de arriba antes de fiarte de algo de aquí.

## 🔌 Interfaces

| Topic o ruta | Qué lleva |
|---|---|
| CAN, FDCAN1 in classic mode | un bus (STACK A) del STM32H757 a hasta ocho Robot Controller Boards; los identificadores del protocolo de relé están en una sola tabla, `tools/can_ids.py`, y los comprueba `tests/test_can_ids.py` |
| SPI + DMA + IRQ pin, 128-byte frames | de la CM5 al STM32H757: tramas fijas `SpiOtaFrame` que coinciden con la estructura de C byte a byte; el puente funciona a 10 MHz por defecto |
| `GET /version`, `GET /counters`, `POST /flash` on 127.0.0.1:8765 | el servicio local del puente SPI: la versión de una placa, los contadores de error de su controlador CAN y un flasheo con respuesta en flujo (JSON delimitado por líneas) de una imagen con su firma Ed25519; `relay=1` llega a una cabeza URTC a través de su Robot Controller Board |
| `tools/image_header.py sign \| keygen \| pubkey` | la referencia en el anfitrión de la cabecera de imagen firmada: hace las firmas y los tokens de bajada de versión que comprueban los cargadores, y de ella se genera `tests/image_header_vectors.h` para que los lados C y Python no se separen |

## ⚙️ Configuración

El firmware se configura al compilarse, mediante variables de entorno; el puente SPI toma sus ajustes de su línea de órdenes.

| Variable | Por defecto | Qué fija |
|---|---|---|
| `HYDRA_UMC_RELEASE` | `0` | con `1` los cargadores llevan la tabla de confianza de `docs/image_trust.json` en lugar de la clave de desarrollo; la compilación se detiene si `HYDRA_FW_UPDATE_PUBKEY_HEX` o `HYDRA_FW_HMAC_KEY_HEX` están definidas, porque no las lee |
| `HYDRA_UMC_SKIP_HOST_TESTS`, `HOST_CC` | `0`, el compilador del sistema | omite las pruebas lógicas de host del paso 1b, o nombra el compilador de C que usan |
| `python -m spi_bridge run --spi-speed-hz --host --port --collector-url` | `10000000`, `127.0.0.1`, `8765` | el reloj SPI, dónde escucha el servicio HTTP local y la dirección del HYDRA-UMC-TELEMETRY-COLLECTOR al que el puente puede informar (como mucho un informe por segundo) |

## 🚀 Inicio rápido

Compilar el firmware requiere la cadena de herramientas Arm GNU (`arm-none-eabi-gcc` 10.3 o superior), `git` y `python`; las pruebas de host solo necesitan un compilador de C normal y Python. El mismo script funciona en Linux, macOS y Windows.

```bash
python3 tools/build_firmware.py                      # builds every MCU target and runs the host tests (step 1b)
python3 tools/build_firmware.py g474                 # only the Robot Controller Board; h745 builds only the Kinematic Brain
python tools/verify_firmware_inventory.py            # read-only check of the committed six-component firmware inventory
python -m unittest discover -s tests -p 'test_*.py'  # the Python tests of the firmware sources, the image header and the CAN identifiers
```

### ENTORNO DE DESARROLLO

Lo que las propias máquinas de desarrollo de este proyecto tienen realmente
instalado y verificado funcionando (`tools/build_firmware.py`,
objetivos `g474`/`h745`/por defecto, 0 errores) - no una lista teórica:

* 🔧 **ARM GNU Toolchain** (`arm-none-eabi-gcc` 10.3+) - compila cada objetivo
  de firmware MCU. No se usan ni se requieren archivos de proyecto
  STM32CubeIDE/CubeMX para compilar -
  `tools/build_firmware.py` obtiene las propias fuentes
  HAL/CMSIS de ST directamente de sus repositorios oficiales de GitHub y
  ejecuta el compilador directamente, la misma filosofía que ya estableció
  el propio `tools/build_firmware.py` del repositorio hermano
  `URTC`.
* 🧩 **VS Code + extensiones** (`.vscode/extensions.json` lista todas
  estas): [STM32 VS Code Extension](https://marketplace.visualstudio.com/items?itemName=stmicroelectronics.stm32-vscode-extension)
  (integración de proyecto/compilación/depuración), **Cortex-Debug**
  (depuración SWD/JTAG - independiente de `tools/build_firmware.py`, útil cuando
  exista hardware real), **C/C++** (IntelliSense en cada archivo fuente de
  firmware/host), **Python** (scripts del pipeline de `ai_inference/`),
  **Hex Editor** (inspeccionar la salida de firmware `.bin`), **YAML**
  (configuración propia de MediaMTX de `video_streamer/`). Abre el
  repositorio, acepta el aviso de extensiones recomendadas, y usa
  **Terminal → Run Task** para las tareas de compilación ya preconfiguradas
  (`.vscode/tasks.json`).
* 🗂️ **git** - tanto para este propio repositorio como para el propio
  vendoring de tags fijos de los paquetes HAL/CMSIS de ST que hace
  `tools/build_firmware.py` (cacheado bajo `build/`, en gitignore, vuelto a obtener
  con `--clean`).

## 🧪 Pruebas

1793 pruebas automáticas se ejecutan con `python -m unittest discover -s tests -p 'test_*.py'`. Ese número suma las pruebas de las fuentes del firmware, la cabecera de imagen firmada y los identificadores CAN y las del puente SPI de la CM5 (las del puente SPI se ejecutan aparte, con `PYTHONPATH=src/cm5_host/spi_bridge:src/cm5_host/spi_bridge/tests` y `-s src/cm5_host/spi_bridge/tests`). La lógica en C de los cargadores de arranque y del relé la comprueban otros programas compilados con un compilador de C normal del anfitrión, en el paso 1b de `tools/build_firmware.py`. Ninguna necesita una placa.

El CI ejecuta `HYDRA_UMC_CI=1 python tools/ci_validate.py`, que comprueba el manifiesto, los documentos, los ocho README y las imágenes.

## 🏗️ Compilación y publicación

**Linux, macOS, Windows:**
```bash
python3 tools/build_firmware.py          # compila cada objetivo MCU (Robot Controller Board + Kinematic Brain, ambos núcleos)
python3 tools/build_firmware.py g474     # solo Robot Controller Board
python3 tools/build_firmware.py h745     # solo Kinematic Brain (ambos núcleos)
python3 tools/build_firmware.py --clean  # borra primero la caché de HAL/CMSIS obtenida
```

**Compilación manual (cualquier SO, sin el script):** el script automatiza
exactamente los pasos de `docs/COMPILE_STM32G474.md` y
`docs/COMPILE_STM32H745.md` - obtiene las fuentes fijas de
HAL/CMSIS/FreeRTOS listadas al principio de
`tools/build_firmware.py`, compila los módulos HAL y los
archivos de arranque/sistema de cada objetivo con `arm-none-eabi-gcc` (las
flags/listas de módulos están listadas en ese mismo script), luego enlaza
cada bootloader y aplicación contra su propio script de enlazado (`*.ld`,
junto a su fuente) con `arm-none-eabi-gcc`/`-Wl,--gc-sections` y convierte con
`arm-none-eabi-objcopy` a `.bin`/`.hex`. Esos dos archivos
`docs/COMPILE_*.md` son la referencia autoritativa paso a paso si prefieres
no ejecutar ninguno de los scripts - los scripts existen para automatizarlos,
no para reemplazarlos como fuente de verdad.

La salida termina en `firmware/`, que no se guarda en git (figura en
`.gitignore`): las imágenes oficiales las compila el flujo manual de
compilación del firmware y se publican como ficheros de una release, que es de
donde las descargan HYDRA-UMC-STUDIO y HYDRA-UMC-SUITE.
Ver `docs/COMPILE_STM32G474.md` y `docs/COMPILE_STM32H745.md` para
exactamente qué hace cada paso y por qué - y el propio `README.md` de cada
carpeta de firmware para el estado actual. Los **bootloaders** de los 3
objetivos (G474, H7 CM7, H7 CM4) son implementaciones reales y
funcionales de CAN-OTA/SPI-OTA (verificación CRC-32 + firma Ed25519,
verificar-en-el-slot-de-respaldo-antes-de-copiar-al-principal, la misma
disciplina anti-brickeo que el propio bootloader de URTC) - compilando limpio
de principio a fin, todavía no verificados contra hardware real. Las
**aplicaciones** siguen siendo pruebas de humo FreeRTOS de GPIO-toggle
verificadas por compilación, todavía no el firmware real de
movimiento/visión/relé. Ver `docs/architecture.md` (especialmente la tabla
de estado de la sección 6 y las limitaciones de seguridad conocidas y
aceptadas de la sección 8) para exactamente qué es real frente a lo que
sigue abierto.

> **Estado de seguridad:** este repositorio todavía no contiene ninguna ruta de E-STOP, límites por software, enclavamientos de seguridad, el volcado a FRAM por pérdida de alimentación (PVD) ni ningún comando de movimiento. Allí donde las secciones anteriores (u otro proyecto del ecosistema) los describen, es el diseño previsto: nada debe depender de ello para la seguridad hasta que esté implementado y probado en una placa real. Lo que hacen hoy las aplicaciones: las del CM4 y del G474 ejecutan el sondeo/respuesta AXIS_STATUS de STACK A y el túnel de relé de Tier 2/3; la del CM7 sigue siendo una prueba de humo con GPIO-toggle.

Los seis componentes del firmware (tres cargadores de arranque y tres aplicaciones, un par por chip o núcleo) tienen cada uno su versión. Compilar nunca la cambia: `tools/build_firmware.py` y `.bat` solo la informan. Subir versiones es el comando explícito `python bump_firmware_versions.py` (`--list` las muestra), y `python show_component_version.py` imprime la versión de un componente. La versión del propio repositorio es la de la aplicación de la G474: `python tools/hydra_project_tool.py bump` la sube (el manifiesto la sigue) como en cualquier otro repositorio.

## 🩺 Resolución de problemas

| Ves | Porque | Haz |
|---|---|---|
| «los cargadores aceptan actualizaciones firmadas con la semilla de DESARROLLO, que es pública» | La compilación se hizo sin `HYDRA_UMC_RELEASE=1` | Vale para un banco de pruebas; para cualquier placa que otra persona pueda alcanzar, crea un par de claves con `python tools/image_header.py keygen`, pon la clave pública en `docs/image_trust.json`, escribe las cabeceras con `python tools/image_trust.py headers` y compila las versiones con `HYDRA_UMC_RELEASE=1` |
| «arm-none-eabi-gcc no encontrado» | La cadena de herramientas Arm GNU no está instalada o no está en `PATH` | Instálala (el script prueba `apt` en Linux) y vuelve a compilar; las pruebas de host del paso 1b solo necesitan un compilador de C normal |
| El puente SPI no abre el dispositivo, o `SPI transfer returned ... bytes` | El transporte real necesita `spidev` y `gpiod` en una CM5 con el dispositivo SPI activado, y un STM32H757 al otro lado; ninguno existe aún, así que el puente solo se ha ejercitado con simulaciones | Usa el transporte simulado de las pruebas hasta que exista una placa |
| `tools/build_firmware.py` termina con FAIL en una prueba de host | Las copias de una fuente que comparten los tres cargadores se han separado, o `tests/image_header_vectors.h` es más viejo que `tools/image_header.py` | Ejecuta `python tools/gen_image_header_vectors.py` y `python -m unittest discover -s tests` para ver qué copia difiere |

## 📂 Estructura del repositorio

<p align="center">
  <img src="images/repository-structure.svg" alt="Repository structure of HYDRA-UMC" width="100%">
</p>

<details>
<summary>Versión en texto del árbol</summary>

```text
HYDRA-UMC/
├── src/
│   ├── cm5_host/                    Aplicaciones Linux userspace que corren ENCIMA de la propia imagen de os/
│   ├── mcu_stm32h757/               Firmware del Kinematic Brain (Nivel 0) - doble núcleo
│   └── mcu_stm32g474/               Firmware de la Robot Controller Board (Nivel 1) - un solo núcleo, + su propio boot/
├── .vscode/                         Extensiones recomendadas + tareas de build - ver "Entorno de Desarrollo" abajo
├── config/                          configuración de la máquina de la placa controladora (categoría de paro, entrada de paro de emergencia, programación de producción)
├── docs/                            arquitectura, referencias de compilación, asignación de pines, protocolo CAN, hojas de datos
├── hardware/                        los dos diseños de placa; aún sin esquema
├── tests/                           Pruebas en el ordenador: la lógica en C de los bootloaders y del relé (stubs/ sustituye al HAL, image_header_vectors.h guarda los vectores de referencia) y pruebas en Python de las herramientas
├── os/                              Imagen de SO del anfitrión (banco piloto CM5 hoy, imagen del Jetson por definir) - elección de SO base, unidades systemd, aprovisionamiento de primer arranque
├── images/                          Banner, capturas, icono, splash
├── tools/                           herramientas del proyecto y comprobaciones del CI
├── firmware_base/                   Los ficheros iguales en los tres bootloaders STM32, que tools/sync_firmware_base.py mantiene iguales a sus copias
├── .github/                         flujo de CI y plantillas de incidencias
├── build-test.sh / build-test.bat   Comprobación de build/compilación sin subir versión
├── generate_manifest.py             Regenera firmware/firmware_manifest.json (versiones/CRC32) tras una compilación completa
├── bump_version.py                  Incremento de versión tipo cuentakilómetros de un componente
├── bump_firmware_versions.py        Sube las seis versiones de componente, de forma explícita
├── show_component_version.py        Muestra la versión que ya tiene un componente
├── bump_manifest_version.py         Sincroniza la versión de hydra-umc.project.json con la nativa (--sync)
├── CHANGELOG.md                     qué cambió en cada versión
├── hydra-umc.project.json           manifiesto: versión, madurez, familia
└── test.sh                          comprobación de compilación sin cambios
```

</details>

## 🗺️ Hoja de ruta y límites conocidos

Lo que existe hoy se limita a los tres cargadores de arranque, las aplicaciones de comunicación de la CM4 y la G474 y el puente SPI del lado de la CM5; el resto de la especificación es diseño. No se ha montado ni probado ninguna placa propia, las dos carpetas de placa aún no tienen esquema, y las aplicaciones son pruebas de humo de FreeRTOS que conmutan un pin, no el firmware de movimiento, visión y relé. Los cargadores y el puente se prueban en un ordenador anfitrión; el firmware se ha probado en banco con placas Nucleo/G474, sin ninguna placa de este diseño montada.

## 🌍 Idiomas

Este README y los documentos del repositorio existen en ocho idiomas: inglés, español, alemán, francés, italiano, japonés, chino y portugués (Portugal). Se escriben a la vez y el CI comprueba que los ocho ficheros tengan las mismas secciones y los mismos enlaces. Este repositorio no tiene pantalla ni catálogo de mensajes propios, así que no hay cadenas de interfaz que traducir.

## 🔗 Proyectos relacionados

Este proyecto es parte del ecosistema de robótica HYDRA-UMC del mismo autor (JuanenRac / Electro Hobby 3D). Vale la pena conocerlo, ya que una petición podría en realidad ser sobre alguno de estos en vez de sobre este repositorio.

**Directamente Relacionados** — proyectos que se conectan directamente a este firmware
- **[URTC](https://github.com/JuanenRac/URTC)** — firmware para la placa física del Universal Robot Tool Controller, más de 25 perfiles de herramienta por bus CAN; el firmware del cabezal de herramienta que monta cada brazo robótico que controla esta placa, un salto más allá por su propio enlace CAN.
- **[HYDRA-UMC-OS](https://github.com/JuanenRac/HYDRA-UMC-OS)** — capa de producto reproducible sobre Raspberry Pi OS para el CM5: agente de solo lectura, config/perfiles validados, aprovisionamiento WiFi de primer contacto; el sistema operativo del banco piloto con la CM5 (la imagen para el host Jetson aún no está definida).
- **[HYDRA-UMC-SERVER](https://github.com/JuanenRac/HYDRA-UMC-SERVER)** — el backend headless real (REST/WebSocket) con el que habla de verdad cada cliente de control; su propio servicio `spi_bridge` habla con este firmware a través de la conexión SPI-OTA real CM5↔STM32H757.
- **[HYDRA-UMC-VISION-NODE](https://github.com/JuanenRac/HYDRA-UMC-VISION-NODE)** — nodo de integración para el pipeline de visión Hailo-8, con una comprobación real de disponibilidad de hardware por etapa; todavía no existe ningún bucle de percepción/E-STOP contra este firmware.
- **[HYDRA-UMC-SAFETY-ZONES](https://github.com/JuanenRac/HYDRA-UMC-SAFETY-ZONES)** — lógica v0 de invasión de zona, vigencia de calibración y solicitud de E-STOP que toma las posiciones de los objetos de un fichero; ningún detector la alimenta y todavía no hay un E-STOP físico conectado.
- **[HYDRA-UMC-VISUAL-SERVOING-API](https://github.com/JuanenRac/HYDRA-UMC-VISUAL-SERVOING-API)** — ley de corrección Position-Based Visual Servoing con autorización condicionada al estado de zona; todavía sin estimación de pose por cámara.
- **[HYDRA-UMC-ORCHESTRATOR](https://github.com/JuanenRac/HYDRA-UMC-ORCHESTRATOR)** — nodo de integración con un contrato real de informe de salud gRPC/Protobuf y una máquina de estados de misión; coordina varias unidades HYDRA-UMC como un enjambre.
- **[HYDRA-UMC-TWIN](https://github.com/JuanenRac/HYDRA-UMC-TWIN)** — nodo de integración para el motor de gemelo digital, con un contrato real de sincronización por compatibilidad de versión; pensado para replicar la cinemática de este firmware cuando exista.
- **[URTC-SMART-RACK](https://github.com/JuanenRac/URTC-SMART-RACK)** — firmware para un rack de montaje de placas con decodificación real de ID de herramienta y lógica de precalentamiento Smart Idle; comparte el mismo bus CAN de herramientas que este firmware.
- **[URTC-VISION-TOOL](https://github.com/JuanenRac/URTC-VISION-TOOL)** — firmware más un compañero de visión real en Python para un cabezal de inspección térmica/RGB; comparte el mismo bus CAN de herramientas que este firmware.

**También Forma Parte del Ecosistema**

*Hardware y Plataforma Base*
- **[HYDRA-UMC-SDK](https://github.com/JuanenRac/HYDRA-UMC-SDK)** — el contrato JSON-Schema compartido y la barrera de software de puerta de trabajos contra la que cada bridge valida sus comandos (no es una función de seguridad certificada).
- **[HYDRA-UMC-CONNECTOR-HUB](https://github.com/JuanenRac/HYDRA-UMC-CONNECTOR-HUB)** — registro declarativo y validador de manifiestos de adaptador para conectores de máquinas externas; extiende la propia idea de contrato del SDK a máquinas externas sin sustituir a los proyectos de pasarela industrial.

*Backend Central y Clientes*
- **[HYDRA-UMC-STUDIO](https://github.com/JuanenRac/HYDRA-UMC-STUDIO)** — panel de control web con visualización 3D multi-robot en tiempo real.
- **[HYDRA-UMC-SUITE](https://github.com/JuanenRac/HYDRA-UMC-SUITE)** — centro de mando de enjambre de escritorio (PySide6) para varios servidores a la vez, empaquetado como ejecutable independiente.
- **[HYDRA-UMC-ANDROID-CONTROL](https://github.com/JuanenRac/HYDRA-UMC-ANDROID-CONTROL)** — app nativa de control para Android con inicio de sesión biométrico y un compañero Wear OS emparejado.
- **[HYDRA-UMC-IOS-CONTROL](https://github.com/JuanenRac/HYDRA-UMC-IOS-CONTROL)** — app de control para iOS/iPadOS (SwiftUI) con sincronización en tiempo real por WebSocket.
- **[HYDRA-UMC-DSI](https://github.com/JuanenRac/HYDRA-UMC-DSI)** — interfaz táctil nativa para la pantalla táctil DSI de 7" a bordo, embebida en el propio CM5.
- **[HYDRA-UMC-EDITOR-URDF](https://github.com/JuanenRac/HYDRA-UMC-EDITOR-URDF)** — creador/editor gráfico de URDF de escritorio que envía los modelos terminados al propio catálogo de STUDIO.
- **[HYDRA-UMC-EDITOR-STL](https://github.com/JuanenRac/HYDRA-UMC-EDITOR-STL)** — editor de escritorio de modelos STL, que transforma/reemplaza/quita/añade piezas reales en el mismo catálogo de modelos que también edita HYDRA-UMC-EDITOR-URDF.
- **[HYDRA-UMC-BRIDGE-AMR](https://github.com/JuanenRac/HYDRA-UMC-BRIDGE-AMR)** — barrera de coordinación para flotas AGV/AMR mediante un publicador MQTT VDA 5050 (probado solo contra una flota emulada).
- **[HYDRA-UMC-BRIDGE-CNC](https://github.com/JuanenRac/HYDRA-UMC-BRIDGE-CNC)** — coordinador de alto nivel para celdas CNC con acceso a estado/bytes de control GRBL (probado solo contra un emulador).
- **[HYDRA-UMC-BRIDGE-DROIDS](https://github.com/JuanenRac/HYDRA-UMC-BRIDGE-DROIDS)** — barrera de coordinación para droides con patas/humanoides, con un emisor de comandos para Boston Dynamics Spot (probado solo contra un emulador).
- **[HYDRA-UMC-BRIDGE-LASER](https://github.com/JuanenRac/HYDRA-UMC-BRIDGE-LASER)** — coordinador de celdas láser que lee 3 señales GPIO de llave/carcasa/enclavamiento (probado solo contra un chip simulado; no puede armar ni disparar un láser).
- **[HYDRA-UMC-BRIDGE-OPENPNP](https://github.com/JuanenRac/HYDRA-UMC-BRIDGE-OPENPNP)** — coordinador de alto nivel seguro para el flujo de placas de pick-and-place OpenPnP.
- **[HYDRA-UMC-BRIDGE-PRINTER3D](https://github.com/JuanenRac/HYDRA-UMC-BRIDGE-PRINTER3D)** — barrera de coordinación segura para impresoras 3D Moonraker/Klipper, con comandos de trabajo reales y controlados.
- **[HYDRA-UMC-BRIDGE-ROS2](https://github.com/JuanenRac/HYDRA-UMC-BRIDGE-ROS2)** — coordinador con un transporte ROS 2 rclpy importado de forma perezosa (todavía no ejecutado contra una instalación de ROS 2).
- **[HYDRA-UMC-BRIDGE-UAV](https://github.com/JuanenRac/HYDRA-UMC-BRIDGE-UAV)** — barrera de coordinación para UAV equipados con cámara, con un emisor de comandos MAVLink (probado solo contra un emulador).

*Plataforma de Herramientas URTC*
- **[URTC-FLASHER](https://github.com/JuanenRac/URTC-FLASHER)** — herramienta de escritorio con GUI para flashear placas URTC, CAN-OTA más SWD/JTAG de chip completo.
- **[URTC-TESTER](https://github.com/JuanenRac/URTC-TESTER)** — herramienta de escritorio de diagnóstico CAN-bus en vivo para placas URTC, un panel por perfil de herramienta.
- **[URTC-WEB-STUDIO](https://github.com/JuanenRac/URTC-WEB-STUDIO)** — alternativa basada en navegador a URTC-TESTER mediante la Web Serial API, sin instalación local.
- **[URTC-GATEWAY](https://github.com/JuanenRac/URTC-GATEWAY)** — pasarela delante del bus CAN de URTC: lista de identificadores permitidos, límite de tasa y clave de sesión; software probado en ordenador, aún no en un bus real.

*Nodo IA de Visión (Hailo-8)*
- **[HYDRA-UMC-DETECTION-HEF](https://github.com/JuanenRac/HYDRA-UMC-DETECTION-HEF)** — registro real de modelos compilados con verificación de carga segura por arquitectura Hailo/checksum.
- **[HYDRA-UMC-VISION-STREAMER](https://github.com/JuanenRac/HYDRA-UMC-VISION-STREAMER)** — generador real de pipeline GStreamer + config MediaMTX, con una frontera de integración HailoRT real.

*Nodo IA Cognitivo (Hailo-10)*
- **[HYDRA-UMC-COGNITIVE-NODE](https://github.com/JuanenRac/HYDRA-UMC-COGNITIVE-NODE)** — nodo de integración para el pipeline cognitivo Hailo-10 (orquestación de LLM/VLA/voz).
- **[HYDRA-UMC-VLA-ENGINE](https://github.com/JuanenRac/HYDRA-UMC-VLA-ENGINE)** — codificación/decodificación real de tokens de acción y generación de trayectoria para un modelo Vision-Language-Action.
- **[HYDRA-UMC-VOICE-UI](https://github.com/JuanenRac/HYDRA-UMC-VOICE-UI)** — front-end de voz real (VAD + analizador de intención) con un relé a Watch acotado y con confirmación.
- **[HYDRA-UMC-SEMANTIC-PLANNER](https://github.com/JuanenRac/HYDRA-UMC-SEMANTIC-PLANNER)** — descomposición real de tareas basada en reglas y recuperación semántica de errores sobre códigos de error del MCU.
- **[HYDRA-UMC-DOCS-QA](https://github.com/JuanenRac/HYDRA-UMC-DOCS-QA)** — búsqueda real de documentos TF-IDF (solo librería estándar) sobre los propios documentos Markdown de este ecosistema.

*Orquestación y Enjambre*
- **[HYDRA-UMC-JOB-DISPATCHER](https://github.com/JuanenRac/HYDRA-UMC-JOB-DISPATCHER)** — cola de trabajos real basada en prioridad con deduplicación, sobre una API HTTP real.
- **[HYDRA-UMC-NODE-HEALING](https://github.com/JuanenRac/HYDRA-UMC-NODE-HEALING)** — watchdog de salud de flota real basado en gRPC, con reintento/backoff y detección de discrepancia de identidad.
- **[HYDRA-UMC-PATH-PLANNER-3D](https://github.com/JuanenRac/HYDRA-UMC-PATH-PLANNER-3D)** — planificador de rutas 3D real basado en RRT, con validación real de colisión de obstáculos/espacio de trabajo.
- **[HYDRA-UMC-SWARM-SYNC](https://github.com/JuanenRac/HYDRA-UMC-SWARM-SYNC)** — sincronización de estado real mediante CRDT LWW-Element-Map, con pruebas de propiedades para convergencia multi-celda.

*Gemelo Digital y Simulación*
- **[HYDRA-UMC-HIL-BRIDGE](https://github.com/JuanenRac/HYDRA-UMC-HIL-BRIDGE)** — enrutador hardware-in-the-loop con un enclavamiento de software por colisión entre simulación y hardware real (probado sin hardware real).
- **[HYDRA-UMC-PHYSICS-REPLICA](https://github.com/JuanenRac/HYDRA-UMC-PHYSICS-REPLICA)** — cinemática directa real y validación de límites articulares sobre un subconjunto real de URDF.
- **[HYDRA-UMC-SYNTHETIC-DATA-GEN](https://github.com/JuanenRac/HYDRA-UMC-SYNTHETIC-DATA-GEN)** — generador real de escenas 2D procedurales con exportación de anotaciones YOLO/COCO.

*Datos y Analítica*
- **[HYDRA-UMC-DATALAKE](https://github.com/JuanenRac/HYDRA-UMC-DATALAKE)** — almacén de series temporales real respaldado por sqlite3, con una API HTTP real de ingesta/consulta.
- **[HYDRA-UMC-ANOMALY-DETECTOR](https://github.com/JuanenRac/HYDRA-UMC-ANOMALY-DETECTOR)** — detector de anomalías real basado en FFT + línea base estadística, con monitorización de deriva.
- **[HYDRA-UMC-PRODUCTION-REPORTS](https://github.com/JuanenRac/HYDRA-UMC-PRODUCTION-REPORTS)** — cálculo real de OEE/disponibilidad sobre el histórico de DATALAKE, con exportación CSV reproducible.
- **[HYDRA-UMC-TELEMETRY-COLLECTOR](https://github.com/JuanenRac/HYDRA-UMC-TELEMETRY-COLLECTOR)** — pipeline real de ingesta CAN/WebSocket hacia DATALAKE, con deduplicación por secuencia.

*Pasarela Industrial*
- **[HYDRA-UMC-GATEWAY-INDUSTRIAL](https://github.com/JuanenRac/HYDRA-UMC-GATEWAY-INDUSTRIAL)** — nodo de integración que retransmite a protocolos industriales, con una capa real de lista blanca de comandos/contrapresión.
- **[HYDRA-UMC-OPCUA-SERVER](https://github.com/JuanenRac/HYDRA-UMC-OPCUA-SERVER)** — espacio de direcciones OPC-UA real, verificado con una sesión de cliente real del protocolo binario.
- **[HYDRA-UMC-MQTT-BROKER](https://github.com/JuanenRac/HYDRA-UMC-MQTT-BROKER)** — broker MQTT real con autenticación por cliente opcional y ACL de tópicos.
- **[HYDRA-UMC-MTCONNECT-ADAPTER](https://github.com/JuanenRac/HYDRA-UMC-MTCONNECT-ADAPTER)** — endpoints XML reales `/probe` y `/current` de MTConnect, con salida en modo degradado.

*Herramientas Complementarias y Operaciones del Ecosistema*
- **[HYDRA-UMC-DASHBOARD-AI](https://github.com/JuanenRac/HYDRA-UMC-DASHBOARD-AI)** — paneles de Resúmenes Inteligentes y Resaltado de Anomalías sobre DATALAKE/ANOMALY-DETECTOR, con un respaldo estadístico honesto.
- **[HYDRA-UMC-TOOL-CLI](https://github.com/JuanenRac/HYDRA-UMC-TOOL-CLI)** — CLI de flota con un contrato real y estable de códigos de salida, cliente real y en vivo de la propia API de HYDRA-UMC-SERVER.
- **[HYDRA-UMC-WATCH](https://github.com/JuanenRac/HYDRA-UMC-WATCH)** — app compañera de WearOS con patrones de alerta háptica y un relé de voz al teléfono emparejado (todavía no ejecutada en un reloj físico).
- **[HYDRA-UMC-UPDATER](https://github.com/JuanenRac/HYDRA-UMC-UPDATER)** — herramienta administrativa de escritorio que descubre, clona y actualiza cada repositorio de este ecosistema.
- **[HYDRA-UMC-OS-REBUILDER](https://github.com/JuanenRac/HYDRA-UMC-OS-REBUILDER)** — herramienta de escritorio Windows/Linux que construye una imagen de la CM5 lista para grabar, precargada con las versiones más actuales del ecosistema, con configuración de primer arranque de Wi-Fi/usuario/SSH al estilo de Raspberry Pi Imager.
- **[HYDRA-UMC-OPS-AGENT](https://github.com/JuanenRac/HYDRA-UMC-OPS-AGENT)** — coordinador de incidencias de mantenimiento: un rol edge de bajo privilegio recopila un snapshot de inventario/salud saneado, un rol control-plane lo renderiza de solo lectura y pide a un proveedor de IA que sugiera un diagnóstico - nunca aplica un parche ni despliega nada.
- **[HYDRA-UMC-DOCS](https://github.com/JuanenRac/HYDRA-UMC-DOCS)** — el centro de documentación y herramientas del ecosistema: arquitectura, interfaces, base de seguridad, matriz de capacidades y un catálogo de proyectos generado a partir de cada manifiesto.

## 📚 Documentación

Dónde leer más:

* [docs/SOURCE_MAP.md](docs/SOURCE_MAP.md) - cada fichero del repositorio con una línea sobre lo que hace
* [docs/HARDWARE_SPECIFICATION.md](docs/HARDWARE_SPECIFICATION.md) - la especificación del diseño: once subsistemas, del ordenador anfitrión a la cabeza de herramienta (un fichero por idioma)
* [docs/DSI_EN_H757.md](docs/DSI_EN_H757.md) - la pantalla en el STM32H757: la interfaz que sigue mostrando el estado y parando la máquina cuando el Jetson no responde, sus modos, reglas de seguridad y fases
* [docs/UI_STACK_H757.md](docs/UI_STACK_H757.md) - la elección de la biblioteca que dibuja la interfaz, con el presupuesto de flash, RAM y SDRAM frente al mapa de memoria del H757
* [Base de seguridad del ecosistema](https://github.com/JuanenRac/HYDRA-UMC-DOCS/blob/main/docs/SECURITY_BASELINE.md)
* [Modelo de amenazas del ecosistema](https://github.com/JuanenRac/HYDRA-UMC-DOCS/blob/main/docs/THREAT_MODEL.md)
* [Historial de cambios de este repositorio](CHANGELOG.md)
* [Licencia de este repositorio](LICENSE.md)

## 🤝 Contribuir y comunidad

* Antes de un pull request ejecuta `HYDRA_UMC_CI=1 py -3 tools/ci_validate.py` (o `HYDRA_UMC_CI=1 python3 tools/ci_validate.py`): debe imprimir `CI_VALIDATION=PASS`. No ejecutes `build.sh` ni `build.bat` para esta comprobación; compilar no es comprobar.
* Los ocho README se escriben desde una sola fuente en HYDRA-UMC-DOCS; no los edites a mano. Cambia la fuente y vuelve a escribirlos con `tools/make_readmes.py`.
* No afirmes en un README lo que no se ha ejecutado: di «simulado» o «sin probar en hardware» cuando esa sea la verdad.
* Mira [CONTRIBUTING.md](CONTRIBUTING.md), el [código de conducta](CODE_OF_CONDUCT.md), [SECURITY.md](SECURITY.md) y [SUPPORT.md](SUPPORT.md).

## 👤 AUTOR

**JuanenRac (Electro Hobby 3D)** · electrohobby3d@gmail.com

## 📜 LICENCIA

GPL-3.0-or-later - [LICENSE](LICENSE).
