<!-- =============================================================================
HYDRA-UMC - Universal Machines Controller: board design, bootloaders and the SPI bridge
Copyright (C) JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
GPL-3.0-or-later - see LICENSE
============================================================================= -->

<p align="center">
  <img src="images/HYDRA_UMC_BANNER.svg" alt="HYDRA-UMC banner" width="100%">
</p>

# 🚀 HYDRA-UMC

<p align="center"><a href="README.md">🇺🇸 English</a> | <a href="README_spa.md">🇪🇸 Español</a> | <a href="README_fra.md">🇫🇷 Français</a> | <a href="README_ita.md">🇮🇹 Italiano</a> | 🇩🇪 <b>Deutsch</b> | <a href="README_zho.md">🇨🇳 简体中文</a> | <a href="README_jpn.md">🇯🇵 日本語</a> | <a href="README_por.md">🇵🇹 Português</a></p>

### 🤖 Die ultimative Dual-Core-Mikrofabrik- und Multi-Roboter-Steuerungsplattform (V1.0 - NVIDIA-Jetson-Orin-NX-16-GB-Host mit Hailo-8-KI-Beschleuniger und USB-3.0-Kamera-Hubs)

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

> **Stand von Sicherheit (Safety) und Security:** Dieses Ökosystem ist kein zertifiziertes Sicherheitssystem. Es gibt noch keinen Hardware-E-STOP-Pfad, keine von der Firmware durchgesetzten Grenzen oder Verriegelungen; Bewegungsbefehle haben echte Maschinen nur an einem 3D-Drucker und einem Bestückungsautomaten bewegt (nicht an einer CNC oder einem Laser), und kein Stopp hier ist eine Sicherheitsfunktion; Firmware-Images werden mit CRC-32 und einer Ed25519-Signatur geprüft, und ein Release-Build verweigert die veröffentlichten Entwicklungsschlüssel (die URTC-Bootloader hinter dem Relais verwenden keinen gemeinsamen Schlüssel mehr: die Hauptplatine prüft einen Ed25519-Eintrag gegen eine Tabelle öffentlicher Schlüssel, und eine Erweiterungsplatine installiert ein Abbild nur, wenn die Hauptplatine ihr genau dieses Abbild bestätigt hat); TLS und gegenseitiges TLS sind optional und standardmäßig aus; noch keine eigene Platine wurde bestückt oder getestet. Lesen Sie die [Sicherheitsbasis](https://github.com/JuanenRac/HYDRA-UMC-DOCS/blob/main/docs/SECURITY_BASELINE.md) und das [Bedrohungsmodell](https://github.com/JuanenRac/HYDRA-UMC-DOCS/blob/main/docs/THREAT_MODEL.md), bevor Sie sich für die Sicherheit einer Person auf eine Aussage hier verlassen.

> HYDRA-UMC wird mit Blick auf die funktionale Sicherheit entwickelt, ist jedoch weder nach ISO 13849-1 noch nach einer anderen Norm für funktionale Sicherheit zertifiziert, und keine seiner Stopp- oder Schutzfunktionen darf als zertifizierte Sicherheitsfunktion betrachtet werden.

> **Prüfstand-Protokoll:** Der Betreuer hat dieses Projekt an seinem Prüfstand mit echter Hardware ausprobiert; Einzelheiten des Aufbaus werden nicht veröffentlicht. Das ist weder eine Validierung der eigenen Platine dieses Entwurfs, die noch nicht bestückt ist, noch eine Zertifizierung.

---

## 📋 Auf einen Blick

| | |
|---|---|
| Version | `0.3.8` |
| Reifegrad | Gerüst |
| Tests | 1793 (`python -m unittest discover -s tests -p 'test_*.py'`) |
| Technik | STM32H757 (dual-core) / STM32G474 / FreeRTOS (AMP) / FDCAN in classic mode with no FD frames / SWD/JTAG |
| Ziel | Eine Mikrocontroller-Platine (die Firmware); wird auf einem PC gebaut |
| Auf echter Hardware | Auf einem Prüfstand gelaufen: die Ehrlichkeitsprüfung in diesem README sagt, welche Teile auf echter Hardware liefen |

**Springe zu:** [Überblick](#-überblick) · [Architektur](#-architektur) · [Funktionen](#-funktionen) · [Sicherheit und Schutz](#-sicherheit-und-schutz) · [Schnittstellen](#-schnittstellen) · [Konfiguration](#-konfiguration) · [Schnellstart](#-schnellstart) · [Tests](#-tests) · [Fehlerbehebung](#-fehlerbehebung) · [Struktur des Repositorys](#-struktur-des-repositorys) · [Verwandte Projekte](#-verwandte-projekte)

## 🚦 Projektstatus

Jede Zeile ist ein Teil dieses Repositorys, und die Ampel sagt, wie weit er heute ist. Sie beruht auf dem, was das Repository zeigen kann (Tests, Builds, Läufe), nicht auf dem, was geplant ist.

🟢 Fertig und überprüft · 🟡 Funktioniert, mit bekannten Grenzen · 🟠 Teilweise fertig oder noch nicht überprüft · 🔴 Nicht gemacht oder funktioniert nicht

| Bereich | Stand | Was das hier bedeutet |
|---|---|---|
| Software | 🟠 | Nur Struktur und erste Teile; der größte Teil der Arbeit steht noch aus |
| Tests | 🟡 | 1793 automatische Tests, bei jeder Änderung ausgeführt |
| Echte Hardware | 🟡 | Auf einem Prüfstand gelaufen: die Ehrlichkeitsprüfung in diesem README sagt, welche Teile auf echter Hardware liefen |
| Dokumentation | 🟡 | README in acht Sprachen, bei jeder Änderung gegen das Manifest geprüft |

## 🎯 Überblick

**HYDRA-UMC** (Universal Machines Controller) ist eine verteilte Steuerungsplattform und HMI-Architektur, firmwareseitig noch in einer frühen Phase, vorgesehen für Multi-Achsen-Zellenrobotik, Mikrofabriken, automatisierte Fertigung und komplexe Werkzeugkopf-Orchestrierung.

Entworfen als **heterogene Host + Echtzeit-Co-Prozessor-Architektur**, soll HYDRA-UMC das High-Level-Rendering der Benutzeroberfläche, Computer Vision, KI-Inferenz und Cloud-Konnektivität von der Echtzeit-Schritterzeugung, der Feldbusverwaltung und der Ansteuerung der Leistungselektronik entkoppeln (geplant: Schritterzeugung und Ansteuerung sind noch nicht geschrieben).

> **Zielhardware:** Die Serienplatine ist ein STM32H757 (der SPI-Master der Verbindung) mit einem NVIDIA Jetson Orin NX 16 GB als Host; das Raspberry Pi Compute Module 5 bleibt als Pilot-Entwicklungsprüfstand. Auf der Jetson-Baseboard sitzt der Hailo-8 in einem PCIe-x4-M.2-Steckplatz neben einem NVMe- und einem WLAN/Bluetooth-Steckplatz, und es gibt keinen Hailo-10H. Nichts davon ist auf einer Platine gelaufen. Das Blockdiagramm und die Funktionsliste unten zeichnen diese Ziel-Basisplatine; es ist ein Entwurf, keine gebaute Platine.

> **Plattformen:** Die Plattformprofile (`cm5`, `jetson_orin_nx`, `h745_current`, `h757_target`) sollen konfigurierbar sein, mit dem Jetson als Haupt-Host und Linux (JetPack oder Debian) als System. Der Anschluss der Basisplatine soll später andere 260-polige Rechenmodule aufnehmen (ein Rockchip-RK3588-Modul und eine noch zu entwerfende Adapterkarte für das CM5); diese und ihre Nachfolger sind Kandidaten, keine Zusage.

> **Entwurfsstand:** Die folgenden Abschnitte beschreiben den vorgesehenen Entwurf der Platine und ihrer Firmware. Heute existieren nur die Bootloader, die Kommunikationsanwendungen von CM4 und G474 und die für den CM5-Pilotprüfstand geschriebene SPI-Brücke (siehe den Kasten *Sicherheitsstatus* gegen Ende und die Statustabelle in `docs/architecture.md`). Wo ein Satz unten im Präsens von Bewegungserzeugung, S-Kurven-Profilen, PID-Regelkreisen, Sicherheitsverriegelungen, einem E-STOP, Stromausfallbehandlung, Objekterkennung oder irgendeinem anderen Verhalten der fertigen Platine spricht, ist er als geplant zu lesen: nichts davon ist auf einer bestückten Platine gelaufen.

### 🤖 Mikrofabrik-Fähigkeiten (Entwurfsziele):
* 📡 **Verteiltes Multi-Roboter-Netzwerk:** Geplant: Koordination von bis zu 8 verteilten robotischen Slave-Modulen (zunächst 3, 4, 5 und 6 Achsen; Skalierung auf 7, 8, 9 Achsen und Dual-Roboter-Architekturen in zukünftigen Versionen), die über einen einzigen physischen CAN-Bus verbunden sind.
* 🧠 **Eingebettetes neuronales Coprocessing:** Der NVIDIA Jetson Orin NX 16 GB (bis zu 100 TOPS, Angabe von NVIDIA) führt die Bildverarbeitungs- und KI-Lasten aus und bedient drei M.2-Steckplätze über seine eigenen PCIe-Lanes: einen Hailo-8 (26 TOPS) im PCIe-x4-Key-M-Steckplatz für Mehrstrom-Objekterkennung mit YOLOv8/YOLO11 (geplant; noch läuft kein Detektor), Defektprüfung und PnP-Fiducial-Ausrichtung über alle Kameras, ein NVMe-Laufwerk und ein WLAN/Bluetooth-Modul im Key-E-Steckplatz. Die Jetson-Variante hat keinen Hailo-10H: lokales Schlussfolgern und GenAI (quantisierte LLM/VLA-Modelle, geplant) laufen auf dem Jetson selbst, ohne Umweg über die Cloud.
* 🖥️ **Degradierter Betrieb (Entwurf):** Das DSI-Touch-Display soll am STM32H757 hängen, der die vollständige Oberfläche auf dem Bildschirm ausführen soll, damit H757 und Display (Stopp, Status, Steuerung) auch bei einem Hänger des Jetson weiterarbeiten; nichts davon ist gebaut oder validiert.
* 📐 **Lokale 6-Achsen-Stufe:** Direkte Step/Dir/Enable-Impulserzeugung für 6 lokale Achsen (X, Y1, Y2, Z, E0, E1) für Zusatzbedarfe: zusätzliche Roboter, ATC-Revolver (automatischer Werkzeugwechsler), Förderbandsynchronisation oder XYZ-Tischportale.
* 🎯 **JuanenPNP- und JuanenCNC-Integration:** Direkt kompatibel mit Pick-and-Place-Systemen (LumenPNP-Hardwarestrukturen) und CNC-Einheiten, die mit 10W-optischen Lasermodulen für PCB-Prototyping und SMD-Bestückung ausgestattet sind.
* 👁️ **Octal-Kamera-Vision- und Inspektionsmatrix:** Integrierte doppelte USB-3.0-Controller, die 8x dedizierte USB-Kameraports für Echtzeit-OpenCV-Pick-and-Place-optische Ausrichtung, Wärmeinspektion und Fernstream-Überwachung ansteuern.
* ⚡ **Ansteuerungsmatrix und Wärmemanagement:** Steuert 16 industrielle Low-Side-MOSFET-Kanäle (8 elektropneumatische Ventile + 8 Vakuumpumpen/Venturi-Generatoren) sowie Hochstrom-Bett-Treiber für SMD-Reflow-Löten oder 3D-Druckbetten.
* 🚜 **JuanenBOT-Mobilplattformen:** Skalierbare Kommunikationsarchitektur, die eine Schnittstelle zu robusten 48V-4-Rad-Transportplattformen ermöglicht (50x50x50 cm Rahmen mit omnidirektionalen/Mecanum-Rädern für 100 kg Nutzlast).

## 🧩 Rolle in HYDRA-UMC

**HYDRA-UMC** ist der Entwurf des Universal Machines Controller: ein NVIDIA-Jetson-Orin-NX-Host mit 16 GB, ein Dual-Core-Echtzeitcontroller STM32H757, der SPI-Master gegenüber dem Jetson ist, und bis zu acht Robot Controller Boards an einem CAN-Bus, gedacht für Roboterzellen und Mikrofabriken. Das Raspberry Pi Compute Module 5 bleibt als Pilot-Entwicklungsprüfstand. Heute gibt es die drei Bootloader (signierte Images, Anti-Rollback), die Kommunikationsanwendungen des Gehirn-Kerns und des G474 sowie die SPI-Brücke, die für den Prüfstand mit dem Compute Module 5 geschrieben wurde, an dem die Platine noch SPI-Slave ist; die Master-Rolle gegenüber dem Jetson, die neuen Peripheriegeräte des H757 und jede Validierung auf echter Hardware stehen noch aus, und keine Platine wurde gebaut.

## 🏛️ Architektur

<p align="center">
  <img src="images/architecture.svg" alt="HYDRA-UMC architecture" width="100%">
</p>

<details>
<summary>Textversion des Diagramms (Mermaid)</summary>

```mermaid
flowchart TB
    JETSON["<b>NVIDIA Jetson Orin NX 16 GB (Host / Gehirn)</b><br/>Modul in seinem SO-DIMM-Sockel auf der Basisplatine<br/>Linux (JetPack / Debian)<br/>Touch-UI mit hoher Bildrate (Qt6 / Flutter)<br/>Bahnplanung, G-Code-Parsing &amp; Bild-KI<br/>Server und Dienste des Ökosystems"]

    JETSON -- "PCIe x4 (Key-M-Steckplatz)" --> HAILO8["<b>Hailo-8 M.2 KI-Beschleuniger</b><br/>26 TOPS - schnelle Bildverarbeitung"]
    JETSON -- "PCIe (Key-M-Steckplatz)" --> NVME["<b>NVMe-M.2-SSD</b><br/>Speicher"]
    JETSON -- "PCIe + USB 2.0 (Key-E-Steckplatz)" --> WIFI["<b>WLAN/Bluetooth-M.2-Modul</b>"]
    JETSON -- "USB 3.0 über Hubs" --> HUBS["<b>USB-3.0-Hubs</b><br/>8x USB3-Kameraanschlüsse<br/>(Kam 1-8)"]

    JETSON -- "SPI-Verbindung (der STM32H757 ist der Master)" --> MCU

    subgraph MCU["STM32H757XIH6 Echtzeit-Co-Prozessor (TFBGA240)"]
        direction LR
        CM7["<b>Cortex-M7 mit 480 MHz</b><br/>S-Kurven-Kinematik<br/>Hardware-Timer<br/>Lokale 6-Achsen-Stufe"]
        CM4["<b>Cortex-M4 mit 240 MHz</b><br/>FDCAN1-Controller<br/>Sensorfilterung<br/>Kernübergreifende IPC"]
    end
    MEM["1 MB SRAM / 2 MB interner Dual-Bank-Flash<br/>Dedizierte I2C4-Schnittstelle zum externen F-RAM (FM24CL64B)"]
    MCU --- MEM
    MCU -- "MIPI-DSI-Display" --> DSIDISP["DSI-Touch-Display<br/>vollständige Oberfläche vom H757 ausgeführt (Entwurf)"]

    MCU -- "FDCAN1 - STACK A Bus" --> ROBOTS["Robot-Controller-Boards A1...A8<br/>(bis zu 8 Slave-Module)"]
```

```mermaid
flowchart LR
    FDCAN1["STM32H757<br/>FDCAN1-Controller"] --> XCVR["TCAN1044<br/>Transceiver"] --> BUS["STACK-A-Bus<br/>(Roboter A1 - A8)"]
```

```mermaid
flowchart LR
    MCU["STM32H757<br/>FDCAN1 (STACK A)"] --> RCB["<b>Robot Controller Board</b><br/>x1 pro Roboter, bis zu 8<br/>6x STEP/DIR/EN, Endschalter"]
    RCB -- CAN --> URTC["<b>URTC-Werkzeugkopf</b><br/>+ optionale Erweiterungsplatine"]
    URTC -- CAN --> RCB
```

</details>

## 🖼️ Screenshots

Bildschirme der Bedienoberfläche, am PC vom Referenz-Renderer (`tools/ui_render.py`) mit Beispieldaten gezeichnet: weder die Ausgabe der Firmware noch das Foto eines Displays.

<p align="center">
  <img src="images/screenshots/ui_alarm_dashboard_en.png" alt="Übersicht mit aktivem Alarm" width="100%">
</p>

<p align="center"><em>Die Übersicht der Bedienoberfläche in der Alarmszene: Modus, Stack-Bus, Sicherheitszonen und die stets sichtbare STOP-Taste.</em></p>

<p align="center">
  <img src="images/screenshots/ui_normal_control_en.png" alt="Steuerungsbildschirm" width="100%">
</p>

<p align="center"><em>Der Steuerungsbildschirm mit scharfgeschaltetem Tippbetrieb: Achstasten, Countdown der Freigabe und Aufheben des Stopps durch Gedrückthalten.</em></p>

<p align="center">
  <img src="images/screenshots/ui_alarm_alarms_en.png" alt="Alarmliste" width="100%">
</p>

<p align="center"><em>Die nach Schwere geordnete Alarmliste mit der Quittiertaste.</em></p>

## ✨ Funktionen

Die ausführliche Spezifikation des Entwurfs (elf Subsysteme, vom Host-Rechner bis zum Werkzeugkopf) ist ein eigenes Dokument; jede Zeile unten öffnet ihren Abschnitt:

- [HOST-COMPUTING-SUBSYSTEM (HMI & HOCHNIVEAU)](docs/HARDWARE_SPECIFICATION_deu.md#2--host-computing-subsystem-hmi--hochniveau)
- [PCIE-KI-BESCHLEUNIGER-SUBSYSTEM (DOPPELTE HAILO-8+HAILO-10-NPU)](docs/HARDWARE_SPECIFICATION_deu.md#3--pcie-ki-beschleuniger-subsystem-doppelte-hailo-8hailo-10-npu)
- [DOPPEL-USB-3.0-VISION-SUBSYSTEM (8x KAMERAPORTS)](docs/HARDWARE_SPECIFICATION_deu.md#4--doppel-usb-30-vision-subsystem-8x-kameraports)
- [ECHTZEIT-CO-PROCESSING-SUBSYSTEM (ENTWURF)](docs/HARDWARE_SPECIFICATION_deu.md#5--echtzeit-co-processing-subsystem-entwurf)
- [VERTEILTE FELDBUS-KOMMUNIKATION (EIN CAN-BUS; FDCAN-PERIPHERIE IM KLASSISCHEN MODUS)](docs/HARDWARE_SPECIFICATION_deu.md#6--verteilte-feldbus-kommunikation-ein-can-bus-fdcan-peripherie-im-klassischen-modus)
- [ULTRASCHNELLER NICHTFLÜCHTIGER SPEICHER (SPI FRAM)](docs/HARDWARE_SPECIFICATION_deu.md#7--ultraschneller-nichtflüchtiger-speicher-spi-fram)
- [LOKALE BEWEGUNGS-, ANSTEUERUNGS- UND SENSOR-SUITE](docs/HARDWARE_SPECIFICATION_deu.md#8--lokale-bewegungs--ansteuerungs--und-sensor-suite)
- [STROMVERTEILUNG UND -REGELUNG](docs/HARDWARE_SPECIFICATION_deu.md#9--stromverteilung-und--regelung)
- [INTERPROZESSOR-KOMMUNIKATION (IPC)](docs/HARDWARE_SPECIFICATION_deu.md#10--interprozessor-kommunikation-ipc)
- [HARDWARE-SPEZIFIKATIONEN DER 4-LAGEN-LEITERPLATTE](docs/HARDWARE_SPECIFICATION_deu.md#11--hardware-spezifikationen-der-4-lagen-leiterplatte)
- [ROBOT-CONTROLLER-BOARDS UND URTC-WERKZEUGKOPF (VERTEILTE EBENE)](docs/HARDWARE_SPECIFICATION_deu.md#12--robot-controller-boards-und-urtc-werkzeugkopf-verteilte-ebene)

## 🔒 Sicherheit und Schutz

| Bedrohung | Abwehr | Wo |
|---|---|---|
| Ein gefälschtes oder bearbeitetes Firmware-Image | Auf einen festen 64-Byte-Header (Magic, Version, Hardware-ID, Größe, Vektorwörter, CRC-32) folgen das Image und eine 64-Byte-Ed25519-Signatur über Header und Image; der Bootloader prüft zuerst die Signatur und glaubt nichts im Header, bevor sie verifiziert | `image_header.h`, `tools/image_header.py` |
| Ein altes signiertes Image, das erneut gesendet wird (Rollback) | Ein neues Image muss strikt neuer sein als das installierte (Major, Minor und Patch werden verglichen); ein älteres wird nur mit einem Downgrade-Token akzeptiert, einer Ed25519-Signatur über installierte und Zielversion und den Image-Digest; die Firmware enthält keine Konstante, die ein Downgrade erlaubt | `image_header.h`, `ImageHeader_CheckRollback` |
| Mit den Entwicklungsschlüsseln gebaute Images | Standardmäßig vertrauen die Bootloader einem Entwicklungs-Image-Schlüssel, dessen privater Seed im Repository veröffentlicht ist, und der Build warnt; mit `HYDRA_UMC_RELEASE=1` werden sie mit der Vertrauenstabelle aus `docs/image_trust.json` gebaut (nur öffentliche Schlüssel; `python tools/image_trust.py headers` schreibt die Header), die geschlossen bleibt, bis der Image-Signaturschlüssel in dieser Datei steht; die Platine hält nur öffentliche Schlüssel, der private Seed bleibt beim Eigentümer | `tools/build_firmware.py` |
| Die aus einem geschützten Chip zurückgelesene Anwendung | Mit `HYDRA_READBACK_GATE=1` liefert der Bootloader das Zurücklesen der Anwendung nicht, solange der Ausleseschutz (RDP) aktiv ist; der Schalter ist in einem ausgelieferten Build aus und wartet auf seine Prüfstandszeile | `docs/FIRMWARE_SWITCHES.md` |
| Ein Stromausfall, während der Bootloader seine Metadaten schreibt | Mit `HYDRA_META_AB=1` wird das Metadatenprotokoll in zwei abwechselnd genutzten Sektoren gehalten, sodass ein Ausfall beim Sektorwechsel den Rollback-Zähler bewahrt (die längste Anwendung ist dann 256 KB); in einem ausgelieferten Build an (nur in der Variante mit langem Slot aus), und noch keine Platine hat es ausgeführt | `docs/FIRMWARE_SWITCHES.md` |
| Eine Platine, die hängt | Der G474-Bootloader schärft den unabhängigen Watchdog (IWDG) als allererste Aktion von `main()`, vor `HAL_Init()`, sodass ein Hänger beim Start den Chip zurücksetzt | `src/mcu_stm32g474/boot/bootloader_main.c` |
| Der lokale HTTP-Dienst der SPI-Brücke wird von jemand anderem erreicht | Er lauscht standardmäßig auf 127.0.0.1, nimmt einen Firmware-Body von höchstens 4 MiB an und hält keinen Signierschlüssel: Die Signatur kommt in der Anfrage, erstellt auf dem Rechner mit dem privaten Seed; er hat weder TLS noch eigene Anmeldung, wer an ihn weiterleitet, muss also entscheiden, wer flashen darf | `src/cm5_host/spi_bridge/spi_bridge/http_service.py` |

**Was es heute nie tut:** einen Not-Halt, Software-Grenzen, Verriegelungen, den Sicherungsabzug in den FRAM bei Spannungsverlust oder irgendeinen Bewegungsbefehl bereitstellen; Secure Boot und Ausleseschutz des Flashs werden nicht behauptet. Ein Software-Stopp-Frame auf dem Stack-Bus ist geschrieben und auf dem Host getestet (`docs/ESTOP_CAN.md`); er lief noch nie auf einer Platine und ersetzt keinen Hardware-Not-Halt. Lies den Sicherheitskasten oben, bevor du dich auf etwas hier verlässt.

## 🔌 Schnittstellen

| Topic oder Route | Was es trägt |
|---|---|
| CAN, FDCAN1 in classic mode | ein Bus (STACK A) vom STM32H757 zu bis zu acht Robot Controller Boards; die Kennungen des Relay-Protokolls stehen einmal in `tools/can_ids.py` und werden von `tests/test_can_ids.py` geprüft |
| SPI + DMA + IRQ pin, 128-byte frames | von der CM5 zum STM32H757: feste `SpiOtaFrame`-Frames, die der C-Struktur Byte für Byte entsprechen; die Brücke läuft standardmäßig mit 10 MHz |
| `GET /version`, `GET /counters`, `POST /flash` on 127.0.0.1:8765 | der lokale Dienst der SPI-Brücke: die Version einer Platine, die Fehlerzähler ihres CAN-Controllers und ein Flash als Strom (zeilengetrenntes JSON) eines Images mit seiner Ed25519-Signatur; `relay=1` erreicht einen URTC-Werkzeugkopf über sein Robot Controller Board |
| `tools/image_header.py sign \| keygen \| pubkey` | die Host-Referenz des signierten Image-Headers: Sie erzeugt die Signaturen und Downgrade-Token, die die Bootloader prüfen, und `tests/image_header_vectors.h` wird daraus erzeugt, damit C- und Python-Seite nicht auseinanderlaufen |

## ⚙️ Konfiguration

Die Firmware wird beim Bauen über Umgebungsvariablen konfiguriert; die SPI-Brücke nimmt ihre Einstellungen von der Befehlszeile.

| Variable | Standard | Was sie festlegt |
|---|---|---|
| `HYDRA_UMC_RELEASE` | `0` | mit `1` tragen die Bootloader die Vertrauenstabelle aus `docs/image_trust.json` statt des Entwicklungsschlüssels; der Build bricht ab, wenn `HYDRA_FW_UPDATE_PUBKEY_HEX` oder `HYDRA_FW_HMAC_KEY_HEX` gesetzt ist, weil er sie nicht liest |
| `HYDRA_UMC_SKIP_HOST_TESTS`, `HOST_CC` | `0`, der System-Compiler | überspringt die Host-Logiktests von Schritt 1b oder benennt den C-Compiler, den sie verwenden |
| `python -m spi_bridge run --spi-speed-hz --host --port --collector-url` | `10000000`, `127.0.0.1`, `8765` | der SPI-Takt, wo der lokale HTTP-Dienst lauscht, und die Adresse des HYDRA-UMC-TELEMETRY-COLLECTOR, an den die Brücke berichten kann (höchstens ein Bericht pro Sekunde) |

## 🚀 Schnellstart

Das Bauen der Firmware braucht die Arm-GNU-Toolchain (`arm-none-eabi-gcc` 10.3 oder neuer), `git` und `python`; die Host-Tests brauchen nur einen gewöhnlichen C-Compiler und Python. Dasselbe Skript läuft unter Linux, macOS und Windows.

```bash
python3 tools/build_firmware.py                      # builds every MCU target and runs the host tests (step 1b)
python3 tools/build_firmware.py g474                 # only the Robot Controller Board; h745 builds only the Kinematic Brain
python tools/verify_firmware_inventory.py            # read-only check of the committed six-component firmware inventory
python -m unittest discover -s tests -p 'test_*.py'  # the Python tests of the firmware sources, the image header and the CAN identifiers
```

### ENTWICKLUNGSUMGEBUNG

Was die eigenen Entwicklungsmaschinen dieses Projekts tatsächlich installiert
und funktionierend verifiziert haben
(`tools/build_firmware.py`, Ziele `g474`/`h745`/Standard, 0
Fehler) - keine theoretische Liste:

* 🔧 **ARM GNU Toolchain** (`arm-none-eabi-gcc` 10.3+) - kompiliert jedes
  MCU-Firmware-Ziel. Es werden keine STM32CubeIDE-/CubeMX-Projektdateien
  verwendet oder für den Build benötigt -
  `tools/build_firmware.py` holt STs eigene HAL-/CMSIS-Quellen
  frisch von deren offiziellen GitHub-Repositories und steuert den Compiler
  direkt an, dieselbe Philosophie, die bereits das eigene
  `tools/build_firmware.py` des Schwester-Repositorys `URTC`
  etabliert hat.
* 🧩 **VS Code + Erweiterungen** (`.vscode/extensions.json` listet alle
  davon): [STM32 VS Code Extension](https://marketplace.visualstudio.com/items?itemName=stmicroelectronics.stm32-vscode-extension)
  (Projekt-/Build-/Debug-Integration), **Cortex-Debug** (SWD/JTAG-Debugging -
  unabhängig von `tools/build_firmware.py`, nützlich sobald reale Hardware
  existiert), **C/C++** (IntelliSense über jede
  Firmware-/Host-Quelldatei), **Python** (`ai_inference/`-Pipeline-Skripte),
  **Hex Editor** (Inspektion der `.bin`-Firmware-Ausgabe), **YAML** (die
  eigene MediaMTX-Konfiguration von `video_streamer/`). Öffnen Sie das
  Repository, akzeptieren Sie die Aufforderung für empfohlene Erweiterungen,
  und nutzen Sie **Terminal → Run Task** für die vorkonfigurierten
  Build-Tasks (`.vscode/tasks.json`).
* 🗂️ **git** - sowohl für dieses Repository selbst als auch für das eigene
  tag-fixierte Vendoring der HAL/CMSIS-Pakete von ST durch
  `tools/build_firmware.py` (zwischengespeichert unter `build/`, in gitignore,
  bei `--clean` erneut abgerufen).

## 🧪 Tests

1793 automatische Tests laufen mit `python -m unittest discover -s tests -p 'test_*.py'`. Diese Zahl zählt die Tests der Firmware-Quellen, des signierten Image-Headers und der CAN-Kennungen zusammen mit denen der SPI-Brücke der CM5 (die der SPI-Brücke laufen getrennt, mit `PYTHONPATH=src/cm5_host/spi_bridge:src/cm5_host/spi_bridge/tests` und `-s src/cm5_host/spi_bridge/tests`). Die C-Logik der Bootloader und des Relays prüfen weitere Programme, mit einem gewöhnlichen Host-C-Compiler im Schritt 1b von `tools/build_firmware.py` gebaut. Keiner braucht eine Platine.

Die CI führt `HYDRA_UMC_CI=1 python tools/ci_validate.py` aus; das prüft das Manifest, die Dokumente, die acht READMEs und die Bilder.

## 🏗️ Build und Veröffentlichung

**Linux, macOS, Windows:**
```bash
python3 tools/build_firmware.py          # baut jedes MCU-Ziel (Robot Controller Board + Kinematic Brain, beide Kerne)
python3 tools/build_firmware.py g474     # nur Robot Controller Board
python3 tools/build_firmware.py h745     # nur Kinematic Brain (beide Kerne)
python3 tools/build_firmware.py --clean  # löscht zuerst den vendorten HAL/CMSIS-Cache
```

**Manueller Build (beide Betriebssysteme, ohne das Skript):** Das Skript
automatisiert genau die Schritte aus `docs/COMPILE_STM32G474.md` und
`docs/COMPILE_STM32H745.md` - holt die festgelegten
HAL-/CMSIS-/FreeRTOS-Quellen, die oben in
`tools/build_firmware.py` aufgeführt sind, kompiliert die
HAL-Module und Startup-/System-Dateien jedes Ziels mit `arm-none-eabi-gcc`
(Flags/Modullisten sind in demselben Skript aufgeführt), linkt dann jeden
Bootloader und jede Anwendung gegen sein eigenes Linker-Skript (`*.ld`, neben
seiner Quelle) mit `arm-none-eabi-gcc`/`-Wl,--gc-sections` und konvertiert
mit `arm-none-eabi-objcopy` nach `.bin`/`.hex`. Diese beiden
`docs/COMPILE_*.md`-Dateien sind die maßgebliche, schrittweise Referenz,
falls Sie lieber keines der beiden Skripte ausführen möchten - die Skripte
existieren, um sie zu automatisieren, nicht um sie als Wahrheitsquelle zu
ersetzen.

Die Ausgabe landet in `firmware/`, das nicht in git geführt wird (es steht in
`.gitignore`): Die offiziellen Images baut der manuelle Firmware-Build-Workflow;
sie werden als Dateien eines Releases veröffentlicht, und von dort laden
HYDRA-UMC-STUDIO und HYDRA-UMC-SUITE sie herunter.
Siehe `docs/COMPILE_STM32G474.md` und `docs/COMPILE_STM32H745.md` für
genau das, was jeder Schritt tut und warum - und das eigene `README.md`
jedes Firmware-Ordners für den aktuellen Status. Die **Bootloader** für alle
3 Ziele (G474, H7 CM7, H7 CM4) sind echte, funktionierende
CAN-OTA/SPI-OTA-Implementierungen (CRC-32- und Ed25519-Signaturprüfung,
verifizieren-in-Backup-vor-Kopieren-in-Haupt, dieselbe Anti-Brick-Disziplin
wie der eigene Bootloader von URTC) - kompilieren end-to-end sauber, noch
nicht gegen reale Hardware verifiziert. Die **Anwendungen** sind weiterhin
kompilierungsgeprüfte FreeRTOS-GPIO-Toggle-Smoke-Tests, noch nicht die
reale Bewegungs-/Vision-/Relais-Firmware. Siehe `docs/architecture.md`
(insbesondere die Statustabelle von Abschnitt 6 und die bekannten,
akzeptierten Sicherheitseinschränkungen von Abschnitt 8) für das, was genau
real ist gegenüber dem, was noch offen ist.

> **Sicherheitsstatus:** Dieses Repository enthält noch keinen E-STOP-Pfad, keine Software-Grenzen, keine Sicherheitsverriegelungen, keinen Stromausfall-Dump (PVD) ins FRAM und keinen Bewegungsbefehl. Wo die obigen Abschnitte (oder ein anderes Projekt des Ökosystems) sie beschreiben, ist das der geplante Entwurf: Nichts darf sich für die Sicherheit darauf verlassen, bis er implementiert und auf einer echten Platine getestet ist. Was die Anwendungen heute tun: Die von CM4 und G474 führen die AXIS_STATUS-Abfrage/-Antwort von STACK A und den Tier-2/3-Relay-Tunnel aus; die des CM7 ist weiterhin ein GPIO-Toggle-Smoke-Test.

Alle sechs Firmware-Komponenten (drei Bootloader und drei Anwendungen, ein Paar je Chip oder Kern) haben ihre eigene Version. Das Bauen ändert sie nie: `tools/build_firmware.py` und `.bat` melden sie nur. Versionen erhöht der ausdrückliche Befehl `python bump_firmware_versions.py` (`--list` zeigt sie), und `python show_component_version.py` gibt die Version einer Komponente aus. Die Version des Repositorys selbst ist die der G474-Anwendung: `python tools/hydra_project_tool.py bump` erhöht sie (das Manifest folgt) wie in jedem anderen Repository.

## 🩺 Fehlerbehebung

| Du siehst | Weil | Tu |
|---|---|---|
| „Bootloader akzeptieren mit dem ENTWICKLUNGS-Seed signierte Updates, der öffentlich ist“ | Der Build wurde ohne `HYDRA_UMC_RELEASE=1` gemacht | In Ordnung für den Prüfstand; für jede Platine, die jemand anderes erreichen kann, erzeuge ein Schlüsselpaar mit `python tools/image_header.py keygen`, trage den öffentlichen Schlüssel in `docs/image_trust.json` ein, schreibe die Header mit `python tools/image_trust.py headers` und baue Releases mit `HYDRA_UMC_RELEASE=1` |
| „arm-none-eabi-gcc nicht gefunden“ | Die Arm-GNU-Toolchain ist nicht installiert oder nicht im `PATH` | Installiere sie (das Skript versucht unter Linux `apt`) und baue erneut; die Host-Tests von Schritt 1b brauchen nur einen gewöhnlichen C-Compiler |
| Die SPI-Brücke kann das Gerät nicht öffnen, oder `SPI transfer returned ... bytes` | Der echte Transport braucht `spidev` und `gpiod` auf einer CM5 mit aktiviertem SPI-Gerät und einen STM32H757 am anderen Ende; beides gibt es noch nicht, die Brücke wurde also nur gegen Attrappen geübt | Nutze bis zum Vorhandensein einer Platine den Attrappen-Transport der Tests |
| `tools/build_firmware.py` endet mit FAIL bei einem Host-Test | Die Kopien einer Quelle, die die drei Bootloader teilen, sind auseinandergelaufen, oder `tests/image_header_vectors.h` ist älter als `tools/image_header.py` | Führe `python tools/gen_image_header_vectors.py` und `python -m unittest discover -s tests` aus, um zu sehen, welche Kopie abweicht |

## 📂 Struktur des Repositorys

<p align="center">
  <img src="images/repository-structure.svg" alt="Repository structure of HYDRA-UMC" width="100%">
</p>

<details>
<summary>Textversion des Baums</summary>

```text
HYDRA-UMC/
├── src/
│   ├── cm5_host/                    Linux-Userspace-Anwendungen, die OBEN auf dem eigenen Image von os/ laufen
│   ├── mcu_stm32h757/               Kinematic-Brain-Firmware (Ebene 0) - Dual-Core
│   └── mcu_stm32g474/               Robot-Controller-Board-Firmware (Ebene 1) - Single-Core, + eigene boot/
├── .vscode/                         Empfohlene Erweiterungen + Build-Tasks - siehe "Entwicklungsumgebung" unten
├── config/                          Maschinenkonfiguration der Steuerplatine (Stoppkategorie, Not-Halt-Eingang, Produktionsflash)
├── docs/                            Architektur, Build-Referenzen, Pinbelegungen, CAN-Protokoll, Datenblätter
├── hardware/                        die beiden Platinenentwürfe; noch kein Schaltplan
├── tests/                           Host-Tests: die C-Logik der Bootloader und des Relays (stubs/ ersetzt das HAL, image_header_vectors.h enthält die Referenzvektoren) und Python-Tests der Werkzeuge
├── os/                              OS-Image des Hosts (heute CM5-Pilotprüfstand, Jetson-Image noch zu definieren) - Basis-Betriebssystemwahl, systemd-Units, Erstinbetriebnahme-Provisionierung
├── images/                          Banner, Screenshots, Icon, Splash
├── tools/                           Projektwerkzeuge und CI-Prüfungen
├── firmware_base/                   Die Dateien, die in den drei STM32-Bootloadern gleich sind; tools/sync_firmware_base.py hält ihre Kopien identisch
├── .github/                         CI-Workflow und Issue-Vorlagen
├── build-test.sh / build-test.bat   Build-/Kompilierprüfung ohne Versionserhöhung
├── generate_manifest.py             Regeneriert firmware/firmware_manifest.json (Versionen/CRC32) nach einem vollständigen Build
├── bump_version.py                  ausdrückliche Versionserhöhung
├── bump_firmware_versions.py        Erhöht die sechs Komponentenversionen ausdrücklich
├── show_component_version.py        Gibt die Version aus, die eine Komponente bereits hat
├── bump_manifest_version.py         Synchronisiert die Version von hydra-umc.project.json mit der nativen (--sync)
├── CHANGELOG.md                     was sich in jeder Version geändert hat
├── hydra-umc.project.json           Manifest: Version, Reifegrad, Familie
└── test.sh                          Build-Prüfung ohne Änderungen
```

</details>

## 🗺️ Roadmap und bekannte Grenzen

Was es heute gibt, beschränkt sich auf die drei Bootloader, die Kommunikationsanwendungen von CM4 und G474 und die SPI-Brücke auf der CM5-Seite; der Rest der Spezifikation ist Entwurf. Keine eigene Platine wurde bestückt oder getestet, die beiden Platinenordner enthalten noch keinen Schaltplan, und die Anwendungen sind FreeRTOS-Rauchtests, die einen Pin schalten, nicht die Bewegungs-, Vision- und Relay-Firmware. Bootloader und Brücke werden auf einem Host-Rechner getestet; die Firmware wurde auf dem Prüfstand mit Nucleo/G474-Platinen erprobt, ohne dass eine Platine dieses Entwurfs bestückt ist.

## 🌍 Sprachen

Diese README und die Dokumente des Repositorys gibt es in acht Sprachen: Englisch, Spanisch, Deutsch, Französisch, Italienisch, Japanisch, Chinesisch und Portugiesisch (Portugal). Sie entstehen gemeinsam, und die CI prüft, dass die acht Dateien dieselben Abschnitte und dieselben Links haben. Dieses Repository hat weder eine eigene Oberfläche noch einen eigenen Meldungskatalog, es gibt also keine Oberflächentexte zu übersetzen.

## 🔗 Verwandte Projekte

Dieses Projekt ist Teil des HYDRA-UMC-Robotik-Ökosystems desselben Autors (JuanenRac / Electro Hobby 3D). Gut zu wissen, da eine Anfrage eigentlich eines dieser Projekte betreffen könnte statt dieses Repositorys.

**Direkt verwandt** — Projekte, die direkt an diese Firmware andocken
- **[URTC](https://github.com/JuanenRac/URTC)** — Firmware für die physische Universal-Robot-Tool-Controller-Platine, 25+ Werkzeugprofile über CAN-Bus; die Werkzeugkopf-Firmware, die jeder von dieser Platine angetriebene Roboterarm trägt, eine Station weiter über die eigene CAN-Downlink-Verbindung.
- **[HYDRA-UMC-OS](https://github.com/JuanenRac/HYDRA-UMC-OS)** — reproduzierbare Raspberry-Pi-OS-Produktschicht für den CM5: schreibgeschützter Agent, validierte Konfiguration/Profile, WiFi-Ersteinrichtung; das Betriebssystem des CM5-Pilotprüfstands (das Image für den Jetson-Host ist noch nicht festgelegt).
- **[HYDRA-UMC-SERVER](https://github.com/JuanenRac/HYDRA-UMC-SERVER)** — das reale Headless-Backend (REST/WebSocket), mit dem jeder Steuerungsclient tatsächlich spricht; sein eigener `spi_bridge`-Dienst spricht mit dieser Firmware über die echte CM5↔STM32H757-SPI-OTA-Verbindung.
- **[HYDRA-UMC-VISION-NODE](https://github.com/JuanenRac/HYDRA-UMC-VISION-NODE)** — Integrationsknoten für die Hailo-8-Vision-Pipeline, mit einer echten stufenweisen Hardware-Bereitschaftsprüfung; eine Wahrnehmungs-/E-STOP-Schleife gegen diese Firmware gibt es noch nicht.
- **[HYDRA-UMC-SAFETY-ZONES](https://github.com/JuanenRac/HYDRA-UMC-SAFETY-ZONES)** — v0-Logik für Zonenverletzung, Kalibrierungsaktualität und E-STOP-Anforderung, die Objektpositionen aus einer Datei nimmt; kein Detektor speist sie, und noch kein physischer E-STOP ist angeschlossen.
- **[HYDRA-UMC-VISUAL-SERVOING-API](https://github.com/JuanenRac/HYDRA-UMC-VISUAL-SERVOING-API)** — Position-Based-Visual-Servoing-Korrekturgesetz mit Freigabe abhängig vom Zonenstatus; noch keine Posenschätzung per Kamera.
- **[HYDRA-UMC-ORCHESTRATOR](https://github.com/JuanenRac/HYDRA-UMC-ORCHESTRATOR)** — Integrationsknoten mit einem echten gRPC/Protobuf-Health-Report-Vertrag und einer Missions-Zustandsmaschine; koordiniert mehrere HYDRA-UMC-Einheiten als Schwarm.
- **[HYDRA-UMC-TWIN](https://github.com/JuanenRac/HYDRA-UMC-TWIN)** — Integrationsknoten für die Digital-Twin-Engine, mit einem echten Versionskompatibilitäts-Sync-Vertrag; soll die Kinematik dieser Firmware nachbilden, sobald sie existiert.
- **[URTC-SMART-RACK](https://github.com/JuanenRac/URTC-SMART-RACK)** — Firmware für ein Platinenmontagegestell mit echter Werkzeug-ID-Dekodierung und Smart-Idle-Vorheizlogik; teilt denselben Werkzeug-CAN-Bus wie diese Firmware.
- **[URTC-VISION-TOOL](https://github.com/JuanenRac/URTC-VISION-TOOL)** — Firmware plus ein echter Python-Vision-Begleiter für einen Thermal-/RGB-Inspektionswerkzeugkopf; teilt denselben Werkzeug-CAN-Bus wie diese Firmware.

**Ebenfalls Teil des Ökosystems**

*Kern-Hardware & Plattform*
- **[HYDRA-UMC-SDK](https://github.com/JuanenRac/HYDRA-UMC-SDK)** — der gemeinsame JSON-Schema-Vertrag und die Software-Auftragsschranke, gegen die jede Bridge ihre Befehle validiert (keine zertifizierte Sicherheitsfunktion).
- **[HYDRA-UMC-CONNECTOR-HUB](https://github.com/JuanenRac/HYDRA-UMC-CONNECTOR-HUB)** — deklaratives Adapter-Manifest-Register und Validator für Konnektoren externer Maschinen; erweitert die eigene Vertragsidee des SDK auf externe Maschinen, ohne die Industrie-Gateway-Projekte zu ersetzen.

*Kern-Backend & Clients*
- **[HYDRA-UMC-STUDIO](https://github.com/JuanenRac/HYDRA-UMC-STUDIO)** — Web-Steuerungs-Dashboard mit Echtzeit-3D-Visualisierung mehrerer Roboter.
- **[HYDRA-UMC-SUITE](https://github.com/JuanenRac/HYDRA-UMC-SUITE)** — Desktop-Schwarmleitstand (PySide6) für mehrere Server gleichzeitig, verpackt als eigenständige ausführbare Datei.
- **[HYDRA-UMC-ANDROID-CONTROL](https://github.com/JuanenRac/HYDRA-UMC-ANDROID-CONTROL)** — native Android-Steuerungs-App mit biometrischem Login und einer gekoppelten Wear-OS-Begleit-App.
- **[HYDRA-UMC-IOS-CONTROL](https://github.com/JuanenRac/HYDRA-UMC-IOS-CONTROL)** — iOS/iPadOS-Steuerungs-App (SwiftUI) mit Echtzeit-WebSocket-Synchronisierung.
- **[HYDRA-UMC-DSI](https://github.com/JuanenRac/HYDRA-UMC-DSI)** — native Touch-UI für das eingebaute 7"-DSI-Touchscreen, direkt auf dem CM5 eingebettet.
- **[HYDRA-UMC-EDITOR-URDF](https://github.com/JuanenRac/HYDRA-UMC-EDITOR-URDF)** — grafischer Desktop-URDF-Ersteller/-Editor, der fertige Modelle in STUDIOs eigenen Katalog überträgt.
- **[HYDRA-UMC-EDITOR-STL](https://github.com/JuanenRac/HYDRA-UMC-EDITOR-STL)** — Desktop-STL-Modelleditor, der echte Teile im selben Modellkatalog transformiert/ersetzt/entfernt/hinzufügt, den auch HYDRA-UMC-EDITOR-URDF bearbeitet.
- **[HYDRA-UMC-BRIDGE-AMR](https://github.com/JuanenRac/HYDRA-UMC-BRIDGE-AMR)** — Koordinationsschranke für AGV-/AMR-Flotten über einen VDA-5050-MQTT-Publisher (nur gegen eine emulierte Flotte getestet).
- **[HYDRA-UMC-BRIDGE-CNC](https://github.com/JuanenRac/HYDRA-UMC-BRIDGE-CNC)** — High-Level-Koordinator für CNC-Zellen mit GRBL-Status-/Steuerbyte-Zugriff (nur gegen einen Emulator getestet).
- **[HYDRA-UMC-BRIDGE-DROIDS](https://github.com/JuanenRac/HYDRA-UMC-BRIDGE-DROIDS)** — Koordinationsschranke für laufende/humanoide Droiden, mit einem Boston-Dynamics-Spot-Befehlssender (nur gegen einen Emulator getestet).
- **[HYDRA-UMC-BRIDGE-LASER](https://github.com/JuanenRac/HYDRA-UMC-BRIDGE-LASER)** — Koordinator für Laserzellen, liest 3 Schlüssel-/Gehäuse-/Verriegelungs-GPIO-Signale (nur gegen einen simulierten Chip getestet; kann keinen Laser scharfschalten oder auslösen).
- **[HYDRA-UMC-BRIDGE-OPENPNP](https://github.com/JuanenRac/HYDRA-UMC-BRIDGE-OPENPNP)** — sicherer High-Level-Koordinator für den Leiterplattenfluss von OpenPnP Pick-and-Place.
- **[HYDRA-UMC-BRIDGE-PRINTER3D](https://github.com/JuanenRac/HYDRA-UMC-BRIDGE-PRINTER3D)** — sichere Koordinationsschranke für Moonraker/Klipper-3D-Drucker, mit echten gesicherten Job-Befehlen.
- **[HYDRA-UMC-BRIDGE-ROS2](https://github.com/JuanenRac/HYDRA-UMC-BRIDGE-ROS2)** — Koordinator mit einem träge importierten rclpy-ROS-2-Transport (noch nicht gegen eine ROS-2-Installation ausgeführt).
- **[HYDRA-UMC-BRIDGE-UAV](https://github.com/JuanenRac/HYDRA-UMC-BRIDGE-UAV)** — Koordinationsschranke für kameraausgestattete UAVs, mit einem MAVLink-Befehlssender (nur gegen einen Emulator getestet).

*URTC-Werkzeugplattform*
- **[URTC-FLASHER](https://github.com/JuanenRac/URTC-FLASHER)** — Desktop-GUI-Flash-Tool für URTC-Platinen, CAN-OTA plus Full-Chip-SWD/JTAG.
- **[URTC-TESTER](https://github.com/JuanenRac/URTC-TESTER)** — Desktop-Live-CAN-Bus-Diagnosetool für URTC-Platinen, ein Panel pro Werkzeugprofil.
- **[URTC-WEB-STUDIO](https://github.com/JuanenRac/URTC-WEB-STUDIO)** — browserbasierte Alternative zu URTC-TESTER über die Web-Serial-API, ohne lokale Installation.
- **[URTC-GATEWAY](https://github.com/JuanenRac/URTC-GATEWAY)** — Gateway vor dem CAN-Bus von URTC: Liste erlaubter Kennungen, Ratenbegrenzung und Sitzungsschlüssel; Software auf dem Computer getestet, noch nicht an einem echten Bus.

*Vision-KI-Knoten (Hailo-8)*
- **[HYDRA-UMC-DETECTION-HEF](https://github.com/JuanenRac/HYDRA-UMC-DETECTION-HEF)** — echte Registry für kompilierte Modelle mit Hailo-Architektur-/Prüfsummen-Safe-Load-Verifizierung.
- **[HYDRA-UMC-VISION-STREAMER](https://github.com/JuanenRac/HYDRA-UMC-VISION-STREAMER)** — echter GStreamer-Pipeline- + MediaMTX-Konfigurationsgenerator mit einer echten HailoRT-Integrationsschranke.

*Kognitiver KI-Knoten (Hailo-10)*
- **[HYDRA-UMC-COGNITIVE-NODE](https://github.com/JuanenRac/HYDRA-UMC-COGNITIVE-NODE)** — Integrationsknoten für die Hailo-10-Cognitive-Pipeline (LLM-/VLA-/Sprach-Orchestrierung).
- **[HYDRA-UMC-VLA-ENGINE](https://github.com/JuanenRac/HYDRA-UMC-VLA-ENGINE)** — echte Aktions-Token-Kodierung/-Dekodierung und Trajektoriengenerierung für ein Vision-Language-Action-Modell.
- **[HYDRA-UMC-VOICE-UI](https://github.com/JuanenRac/HYDRA-UMC-VOICE-UI)** — echtes Sprach-Frontend (VAD + Intent-Parser) mit einem begrenzten, bestätigungsgesicherten Watch-Relay.
- **[HYDRA-UMC-SEMANTIC-PLANNER](https://github.com/JuanenRac/HYDRA-UMC-SEMANTIC-PLANNER)** — echte regelbasierte Aufgabenzerlegung und semantische Fehlerbehebung über MCU-Fehlercodes.
- **[HYDRA-UMC-DOCS-QA](https://github.com/JuanenRac/HYDRA-UMC-DOCS-QA)** — echte, nur auf der Standardbibliothek basierende TF-IDF-Dokumentensuche über die eigenen Markdown-Dokumente dieses Ökosystems.

*Orchestrierung & Schwarm*
- **[HYDRA-UMC-JOB-DISPATCHER](https://github.com/JuanenRac/HYDRA-UMC-JOB-DISPATCHER)** — echte prioritätsbasierte Job-Queue mit Deduplizierung, über eine echte HTTP-API.
- **[HYDRA-UMC-NODE-HEALING](https://github.com/JuanenRac/HYDRA-UMC-NODE-HEALING)** — echter gRPC-basierter Flotten-Health-Watchdog mit Retry/Backoff und Identitäts-Mismatch-Erkennung.
- **[HYDRA-UMC-PATH-PLANNER-3D](https://github.com/JuanenRac/HYDRA-UMC-PATH-PLANNER-3D)** — echter RRT-basierter 3D-Pfadplaner mit echter Hindernis-/Arbeitsraum-Kollisionsvalidierung.
- **[HYDRA-UMC-SWARM-SYNC](https://github.com/JuanenRac/HYDRA-UMC-SWARM-SYNC)** — echte CRDT-LWW-Element-Map-Zustandssynchronisation, eigenschaftsgetestet auf Multi-Zellen-Konvergenz.

*Digitaler Zwilling & Simulation*
- **[HYDRA-UMC-HIL-BRIDGE](https://github.com/JuanenRac/HYDRA-UMC-HIL-BRIDGE)** — Hardware-in-the-Loop-Router mit einer Software-Kollisionsverriegelung zwischen Simulation und echter Hardware (ohne echte Hardware getestet).
- **[HYDRA-UMC-PHYSICS-REPLICA](https://github.com/JuanenRac/HYDRA-UMC-PHYSICS-REPLICA)** — echte Vorwärtskinematik und Gelenkgrenzenvalidierung über eine echte URDF-Teilmenge.
- **[HYDRA-UMC-SYNTHETIC-DATA-GEN](https://github.com/JuanenRac/HYDRA-UMC-SYNTHETIC-DATA-GEN)** — echter prozeduraler 2D-Szenengenerator mit YOLO/COCO-Annotationsexport.

*Daten & Analytik*
- **[HYDRA-UMC-DATALAKE](https://github.com/JuanenRac/HYDRA-UMC-DATALAKE)** — echter sqlite3-gestützter Zeitreihenspeicher mit einer echten Ingest-/Abfrage-HTTP-API.
- **[HYDRA-UMC-ANOMALY-DETECTOR](https://github.com/JuanenRac/HYDRA-UMC-ANOMALY-DETECTOR)** — echter FFT- + statistischer Basislinien-Anomaliedetektor mit Drift-Überwachung.
- **[HYDRA-UMC-PRODUCTION-REPORTS](https://github.com/JuanenRac/HYDRA-UMC-PRODUCTION-REPORTS)** — echte OEE-/Verfügbarkeitsberechnung über den DATALAKE-Verlauf, mit reproduzierbarem CSV-Export.
- **[HYDRA-UMC-TELEMETRY-COLLECTOR](https://github.com/JuanenRac/HYDRA-UMC-TELEMETRY-COLLECTOR)** — echte CAN/WebSocket-Ingestion-Pipeline in DATALAKE, mit Sequenz-Deduplizierung.

*Industrie-Gateway*
- **[HYDRA-UMC-GATEWAY-INDUSTRIAL](https://github.com/JuanenRac/HYDRA-UMC-GATEWAY-INDUSTRIAL)** — Integrationsknoten, der zu Industrieprotokollen weiterleitet, mit einer echten Befehls-Allowlist-/Backpressure-Schicht.
- **[HYDRA-UMC-OPCUA-SERVER](https://github.com/JuanenRac/HYDRA-UMC-OPCUA-SERVER)** — echter OPC-UA-Adressraum, verifiziert mit einer echten Binärprotokoll-Client-Session.
- **[HYDRA-UMC-MQTT-BROKER](https://github.com/JuanenRac/HYDRA-UMC-MQTT-BROKER)** — echter MQTT-Broker mit optionaler Pro-Client-Authentifizierung und Topic-ACLs.
- **[HYDRA-UMC-MTCONNECT-ADAPTER](https://github.com/JuanenRac/HYDRA-UMC-MTCONNECT-ADAPTER)** — echte MTConnect-`/probe`- und `/current`-XML-Endpunkte mit Degraded-Mode-Ausgabe.

*Ergänzende Tools & Ökosystembetrieb*
- **[HYDRA-UMC-DASHBOARD-AI](https://github.com/JuanenRac/HYDRA-UMC-DASHBOARD-AI)** — Smart-Summaries- und Anomaly-Highlighting-Panels über DATALAKE/ANOMALY-DETECTOR, mit einem ehrlichen statistischen Fallback.
- **[HYDRA-UMC-TOOL-CLI](https://github.com/JuanenRac/HYDRA-UMC-TOOL-CLI)** — Flotten-CLI mit einem echten, stabilen Exit-Code-Vertrag, ein echter Live-Client der eigenen API von HYDRA-UMC-SERVER.
- **[HYDRA-UMC-WATCH](https://github.com/JuanenRac/HYDRA-UMC-WATCH)** — WearOS-Begleit-App mit haptischen Alarmmustern und einem Sprach-Relay zum gekoppelten Telefon (noch nicht auf einer physischen Uhr ausgeführt).
- **[HYDRA-UMC-UPDATER](https://github.com/JuanenRac/HYDRA-UMC-UPDATER)** — administratives Desktop-Tool, das jedes Repository in diesem Ökosystem entdeckt, klont und aktualisiert.
- **[HYDRA-UMC-OS-REBUILDER](https://github.com/JuanenRac/HYDRA-UMC-OS-REBUILDER)** — Windows/Linux-Desktop-Tool, das ein flashbereites CM5-Image baut, vorgeladen mit den aktuellsten Versionen des Ökosystems, mit Ersteinrichtungs-Konfiguration für WLAN/Benutzer/SSH im Stil von Raspberry Pi Imager.
- **[HYDRA-UMC-OPS-AGENT](https://github.com/JuanenRac/HYDRA-UMC-OPS-AGENT)** — Wartungsvorfall-Koordinator: eine Edge-Rolle mit niedrigem Privileg sammelt einen bereinigten Inventar-/Gesundheits-Snapshot, eine Control-Plane-Rolle rendert ihn schreibgeschützt und bittet einen KI-Anbieter um einen Diagnosevorschlag - wendet nie einen Patch an und stellt nie etwas bereit.
- **[HYDRA-UMC-DOCS](https://github.com/JuanenRac/HYDRA-UMC-DOCS)** — das Dokumentations- und Werkzeugzentrum des Ökosystems: Architektur, Schnittstellen, Sicherheitsbasis, Fähigkeitenmatrix und ein aus jedem Manifest erzeugter Projektkatalog.

## 📚 Dokumentation

Hier steht mehr:

* [docs/SOURCE_MAP.md](docs/SOURCE_MAP.md) - jede Datei des Repositorys mit einer Zeile dazu, was sie tut
* [docs/HARDWARE_SPECIFICATION.md](docs/HARDWARE_SPECIFICATION.md) - die Spezifikation des Entwurfs: elf Subsysteme, vom Host-Rechner bis zum Werkzeugkopf (eine Datei je Sprache)
* [docs/DSI_EN_H757.md](docs/DSI_EN_H757.md) - das Display am STM32H757: die Oberfläche, die den Zustand weiter anzeigt und die Maschine stoppt, wenn der Jetson nicht antwortet, mit Modi, Sicherheitsregeln und Phasen
* [docs/UI_STACK_H757.md](docs/UI_STACK_H757.md) - die Wahl der Bibliothek, die die Oberfläche zeichnet, mit dem Flash-, RAM- und SDRAM-Budget gegen die Speicherkarte des H757
* [Sicherheitsgrundlage des Ökosystems](https://github.com/JuanenRac/HYDRA-UMC-DOCS/blob/main/docs/SECURITY_BASELINE.md)
* [Bedrohungsmodell des Ökosystems](https://github.com/JuanenRac/HYDRA-UMC-DOCS/blob/main/docs/THREAT_MODEL.md)
* [Änderungsprotokoll dieses Repositorys](CHANGELOG.md)
* [Lizenz dieses Repositorys](LICENSE.md)

## 🤝 Mitwirken und Community

* Führe vor einem Pull Request `HYDRA_UMC_CI=1 py -3 tools/ci_validate.py` (oder `HYDRA_UMC_CI=1 python3 tools/ci_validate.py`) aus: Es muss `CI_VALIDATION=PASS` ausgeben. Führe dafür nicht `build.sh` oder `build.bat` aus; Bauen ist keine Prüfung.
* Die acht READMEs entstehen aus einer einzigen Quelle in HYDRA-UMC-DOCS; bearbeite sie nicht von Hand. Ändere die Quelle und schreibe sie mit `tools/make_readmes.py` neu.
* Behaupte in einer README nichts, was nicht gelaufen ist: Schreibe „simuliert“ oder „nicht auf Hardware erprobt“, wo das stimmt.
* Siehe [CONTRIBUTING.md](CONTRIBUTING.md), den [Verhaltenskodex](CODE_OF_CONDUCT.md), [SECURITY.md](SECURITY.md) und [SUPPORT.md](SUPPORT.md).

## 👤 AUTOR

**JuanenRac (Electro Hobby 3D)** · electrohobby3d@gmail.com

## 📜 LIZENZ

GPL-3.0-or-later - [LICENSE](LICENSE).
