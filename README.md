# ambi-tv

Eine Weiterentwicklung von [gkaindl's Framework](https://github.com/gkaindl/ambi-tv) für ein Ambilight mit einem Embedded-Linux-System (z.B. Raspberry), einem USB-Framegrabber und adressierbaren RGB-LED-Stripes

Hier ist eine [Video-Demonstration](https://www.youtube.com/watch?v=gjBJl8lVzbc) des Standard-Modus. Ein Beispiel für die zusätzliche Audio-Funktion findet Ihr [hier](https://youtu.be/Ifz-ns2uNhg).

ambi-tv basiert auf der Idee, einen HDMI-Splitter und einen HDMI-USB-Grabber für das parallele Erfassen des angezeigten Bildes und dessen Darstellung auf einem LED-Stripe zu verwenden. Das funktioniert mit jeder HDMI-Quelle ohne die Notwendigkeit, einen zusätzlichen Computer zu verwenden. 

Die Software ist für eine möglichst einfache Erweiterung und Anpassung ausgelegt.

Mit einem lauffähig zu kaufenden Raspberry Pi ist es sehr leicht, ein eigenständiges Ambilight aufzubauen.


## Unterschiede zum Original-ambi-tv

- der nun ebenfalls optional verfügbare Audiograbber-Treiber ermöglicht die tonabhängige Steuerung der LED (Spektrum-Analyzer), erfordert aber eine Soundkarte/Ton-Eingang am RasPi
- Programme und Parameter können über Netzwerk kontrolliert werden, der Taster ist im Prinzip überflüssig
- eine eigene Bedienoberfläche im Browser (auch für Handys) und eine JSON-API, siehe [Web-Interface](#web-interface)
- verliert der Video-Grabber die USB-Verbindung, wird er automatisch wiedergefunden
- schwarze Balken werden oben und unten sowie links und rechts erkannt
- LED-Farben können per UDP an andere Geräte gesendet oder von dort empfangen werden
- die 3D-Modi Side-by-Side (SBS) und Top-over-Bottom (TOB) können für eine richtig skalierte LED-Ansteuerung aktiviert werden
- neben dem Chiptyp LPD8806 auf dem LED-Stripe werden nun auch die Chiptypen WS280x, WS281x, SK6812 und APA10x unterstützt
- neue DMA lib, damit alle Generationen des Raspi bis einschließlich Raspberry Pi 4 unterstützt werden (der Raspberry Pi 5 wird für WS281x und SK6812 nicht unterstützt)
- die Randerkennung wurde überarbeitet um nicht durch Senderlogos oder Artefakte an den Seitenrändern gestört zu werden
- zusätzliche Lichtmodi ohne Bildsignal: Mood-Light, Weißlicht mit einstellbarer Farbtemperatur, Kaminfeuer und feste Farbe
- es kann eine Minimalhelligkeit der LED festgelegt werden, um das Ambilight auch als einzige Raumbeleuchtung verwenden zu können

## Verwendete GIT-Projekte

Neben dem Grundgerüst von Georg Kaindl wurde auch auf die Vorabeiten von [Karl Stavestrand](https://github.com/karlstav/cava) (Spektrum-Analyzer mit fftw3 und ALSA-Quelle) und [Jeremy Garff](https://github.com/jgarff/rpi_ws281x) (Ansteuerung der WS281x-Chips über PWM und DMA) zurückgegriffen.  

## Hardware Setup

Für den Aufbau des eigenständigen Ambilights werden folgende Komponenten benötigt:

- Raspberry Pi 1-4 oder Zero (beliebige Version mit aktuellem [Raspberry Pi OS](https://www.raspberrypi.com/software/)) mit [Kühlkörpern](https://www.amazon.de/gp/product/B00BB8ZB4U)
- [HDMI-Splitter](https://www.amazon.de/gp/product/B08KFD4XGK): Dieser Splitter unterstützt 4K DV, HDR, ARC und CEC, incl. Downscaler zu 1080p
- [HDMI-Grabber](https://www.amazon.de/gp/product/B08SHMXYPD): 1080p HDMI Grabber zu USB 3.0
- [WS2812B RGB LED Strip](https://www.amazon.de/gp/product/B01CDTEG1O): Die benötigte Länge hängt von der Bildschirmdiagonale ab. (man benötigt einen simplen Pegelwandler von den 3,3V des Raspi auf die 5V der LED - z.B.: 74AHCT125)
- [5V-Netzteil](https://www.amazon.de/gp/product/B081CPF7YC): Die Leistung hängt ab von Länge des LED-Streifens (0.3W/LED + kleine Reserve), unbedingt an beiden Enden einspeisen.
- optional Dreikantleisten (z.B. Balsa, 15x15 mm): mit ihrer Hilfe strahlen die LED an einer senkrechten Fernseher-Rückwand nicht direkt nach hinten an die Wand sondern in einem Winkel von 45° nach außen. Dadurch geht nicht so viel Licht verloren. Die Befestigung kann mit dünnem doppelseitigem Klebeband (ca. 8 mm breit) erfolgen.
- diverse Kabel, Lötwerkzeug

Hardwareaufbau:

- Der Aufbau eines solchen Systems ist z.B. in diesem [Tutorial von 2013 (Archiv)](https://web.archive.org/web/20170724075107/http://www.forum-raspberrypi.de/Thread-tutorial-ambi-tv-ambilight-fuer-hdmi-quellen) gut beschrieben. Es bezieht sich auf das Original-ambi-tv: Die Punkte 3 und 4 (Download und Treiber) sowie die Installation werden durch die Beschreibung hier ersetzt, außerdem sollte das aktuelle Raspberry Pi OS verwendet werden.

- Zur Übersicht noch einmal die Auflistung der vorhandenen Signale:

	Raspberry Pi		Signal
	---------------------------------
	P1/19 (MOSI)		LPD880x/WS280x/APA10x DATA
	P1/23 (SCLK)		LPD880x/WS280x/APA10x CLOCK
	P1/12 (PWM)			WS281x/SK6812 DATA
	P1/5				Taster Pin A
	P1/6				Taster Pin B
    
Hier die Pinbelegung des Raspberry:

![Raspberry Pi Wiring](doc/rpi-wiring.jpg)

Wie oben schon angemerkt, muß bei Verwendung von WS281x-LED das 3,3V-Ausgangssignal des Raspberry mit einem Transistor oder einem Pegelwandlerschaltkreis auf 5V angehoben werden. Ob man den Wandler invertierend oder nichtinvertierend aufbaut ist unerheblich. Man muß die mögliche Invertierung aber später in der Konfigurationsdatei berücksichtigen (`dev-inverse`).

Schaltplan mit einem 74AHCT125 (nichtinvertierend, in der Konfigurationsdatei also `dev-inverse 0` eintragen):

![Schaltplan Pegelwandler mit 74AHCT125](doc/74ahct125.svg)

Die gleiche Schaltung als 3D-Ansicht auf einem Steckbrett (rot = 5V, blau = GND, grün = Daten). Der LED-Stripe wird direkt vom Netzteil versorgt, sein Strom ist für das Steckbrett zu hoch. Die Reihenfolge der Anschlüsse am Stripe ist je nach Hersteller verschieden, es gilt der Aufdruck:

![3D-Ansicht der Schaltung auf einem Steckbrett](doc/74ahct125-3d.jpg)

- Verwendet wird nur einer der vier Treiber. Die Eingänge der übrigen liegen auf GND, ihre Freigabe-Eingänge (OE) auf 5V. Damit sind sie abgeschaltet.
- GND von Raspberry, Netzteil und LED-Stripe müssen miteinander verbunden sein. Die 5V des Netzteils dürfen nicht an einen GPIO-Pin gelangen.
- Der 330Ω-Widerstand gehört in die Datenleitung kurz vor die erste LED, der Elko (mindestens 6,3V, Polung beachten) an die Einspeisung des Stripes und der 100nF-Kondensator direkt an den Baustein.
- Es muß ein 74AH**CT**125 oder 74H**CT**125 sein. Die Typen ohne "T" (74AHC125, 74HC125) erkennen die 3,3V des Raspberry bei 5V Versorgung nicht sicher.

Das HDMI-Signal wird von der zentralen Quelle an den HDMI-Splitter geführt und von dort auf den Fernseher und unseren HDMI-Grabber aufgeteilt.  

## Software Installation
 
Um zu prüfen, ob nach dem Anstecken des USB-Grabbers alle Treiber geladen worden sind, schaut man mit `'ls /dev | grep video'` ob das Gerät "video0" vorhanden ist.

Wird ein SPI-LED-Streifen verwendet, muß sichergestellt werden, daß der SPI-Treiber geladen wird. Das läßt sich am einfachsten über "raspi-config" einstellen.

Nun clonen wir das ambi-tv-Repository mit `'git clone https://github.com/TangoCash/ambi-tv.git ambi-tv'` in das Nutzerverzeichnis (in der Regel "pi"). Mit `'cd ambi-tv'` wechseln wir in das ambi-tv-Verzeichnis und bauen das Projekt mit `'make RPI_ENABLE=1'`, oder mit Audio-Spektrum-Analyzer* `'make RPI_ENABLE=1 AUDIO_ENABLE=1'` Die ausführbare Datei finden wir nun im Verzeichnis "bin".
Zum Installieren mit Autostart führt man `'make install RPI_ENABLE=1'` aus, bzw. `'make install RPI_ENABLE=1 AUDIO_ENABLE=1'`. Hier müssen die gleichen Optionen wie beim Bauen angegeben werden, sonst fehlt die LED-Ansteuerung. **Achtung:** Eine vorhandene `/etc/ambi-tv.conf` wird dabei durch die Beispieldatei überschrieben, eine angepaßte Datei also vorher sichern. Nun wird ambi-tv bei jedem Start des Raspberry automatisch mit gestartet.

*für den Audio-Spektrum-Analyzer werden noch einige Bibliotheken und Tools benötigt. Diese kann man sich durch Eingabe von `'sudo apt-get install git libfftw3-dev libasound2-dev alsa-utils'` installieren.
 Ob der Soundkarten-Treiber geladen wurde, sieht man mit `'arecord -l'`. Die Ausgabe weicht je nach Soundkarte ab, hier z.B. mit dem usbtv-Treiber:

    Liste der Hardware-Geräte (CAPTURE)
    Karte 0: usbtv [usbtv], Gerät 0: USBTV Audio [USBTV Audio Input]
    	Sub-Geräte: 1/1
    	Sub-Gerät #0: subdevice #0
   
Die Kartennummer "0" und Gerätenummer "0" merken wir uns, damit wir später die richtige Soundkarte benutzen können.

Für den LED Simulator wird noch `'sudo apt-get install v4l2loopback-utils'` benötigt und die entsprechenden Abhängigkeiten für python, siehe requirements.txt

Folgende Parameter akzeptiert ambi-tv beim Start:

- `-b/--button-gpio [i]`: Gibt den GPIO-Pin an, an welchem der Taster angeschlossen ist. Geschah das wie oben beschrieben, wäre das die `3` bei einem Raspberry Rev. B  (die `1` bei Rev. A). Standardmäßig wird `-1` verwendet, was bedeutet, daß der Taster ignoriert wird.
- `-f/--file [path]`: Der Pfad zum Konfigurationsfile, welches verwendet werden soll. Ohne Angabe wird `/etc/ambi-tv.conf` verwendet.
- `-h,--help`: Gibt einen Hilfebildschirm aus und beendet dann das Programm wieder.
- `-p,--program [i]`: Programmnummer, welche ambi-tv beim Start aktivieren soll. Standardmäßig ist das die `0`, also das erste Programm.
- `-s,--socketport [i]`: Zusätzlicher Port für das Web-Interface, z.B. `16384` für ältere Plugins, die diesen Port fest eingetragen haben. Ohne Angabe gibt es nur den Port aus der Konfigurationsdatei, siehe [Web-Interface](#web-interface).

Wurde ambi-tv von der Konsole aus gestartet, kann mit der Leertaste zwischen den einzelnen Programmen in der Reihenfolge durchgeschaltet werden, in welcher sie im Konfigurationsfile definiert wurden.  
Mit der `t`-Taste kann man zwischen Pause und Programmlauf hin- und herschalten. Im Pause-Modus sind alle Komponenten deaktiviert.

Mit dem über die Kommandozeile aktiviertem Taster kann durch einmaliges Klicken zwischen Pause und Programmlauf gewechselt werden. Ein "Doppelklick" schaltet ähnlich der Leertaste zwischen den definierten Programmen um. 

Im Repository liegt eine Beispiel-Konfigurationsdatei mit einer Zusammenstellung möglicher Programme. Die Parameter der Konfigurationsdatei werden im Folgenden erläutert.

## Konfigurationsdatei

ambi-tv verwendet eine Konfigurationsdatei für die Definition und Parametrierung von Komponenten und Programmen. Es können sogenannte **components** (also Funktionen) erstellt und parametriert sowie **programs** (also Programme), welche eine Zusammenstellung von Eingangs-, Verarbeitungs- und Ausgabefunktionen darstellen, festgelegt werden.

Eine Komponente ist ein Teil des Datenflusses in ambi-tv. Es gibt Quellen (Video-Grabber, Audio-Grabber oder einfache Binärdatengeneratoren), Prozessoren (Verarbeitungskomponenten, welche die Quelldaten auswerten) und Senken (geben die bearbeiteten Daten an den LED-String weiter). Die gleiche Komponente kann beliebig oft bei feststehendem Komponenten-Namen unter verschiedenen Instanzen-Namen und mit jeweils unterschiedlichen Parametern angelegt werden. Eine Komponentendefinition (zwei Instanzen der gleichen Komponente mit unterschiedlichen Parametern) sieht so aus:

    component_name {
        name            instance_nameA
        settingA        valueA
        settingB        valueB
    }

    component_name {
        name            instance_nameB
        settingA        valueC
        settingB        valueD
    }

Ein Programm besteht aus einer Kombination einzelner Komponenteninstanzen (im Normalfall eine Quelle, ein Prozessor und eine Senke). Es können beliebig viele Programme erstellt werden. Eine Programmdefinition sieht so aus (das "&" Zeichen am Anfang des Programmnamens ist zwingend notwendig):

    &program_name {
        activate        instance_name_source
        activate        instance_name_processor
        activate        instance_name_sink
        ...
    }

Am Einfachsten sieht man die Vorgehensweise in der Beispiel-Konfigurationsdatei.

## Verfügbare Komponenten

Im Moment unterstützt ambi-tv folgende Komponententypen mit ihren Einstellungen:

**v4l2-grab-source**: Der Video-Grabber mit video4linux -> mmap()-basierender Erfassung.  

- `name`: Der Instanzenname der Quelle, unter welchem sie mit den eingestellten Parametern in den Programmen verwendet werden kann.  
- `video-device`: Der Name des geladenen Video-Devices. In der Regel ist das `/dev/video0`. Verliert der Grabber die USB-Verbindung, sucht ambi-tv ihn von selbst wieder, auch wenn er danach eine andere Nummer hat (z.B. `/dev/video1`). Bleibt er länger als etwa 10 Sekunden weg, wird auch ein anderer USB-Grabber verwendet.  
- `video-width`, `video-height`: Die Bildgröße in Pixeln, die der Grabber liefern soll, z.B. `720` und `480`. Welche Größen möglich sind, zeigt `'v4l2-ctl --list-formats-ext'` (Paket v4l-utils). Kleine Bilder reichen für das Ambilight aus und entlasten den Raspberry.  
- `video-format`: Das Bildformat. Hier muß `YUYV` eingetragen werden. Ohne Angabe wird vom Grabber `MJPEG` angefordert, das ambi-tv nicht auswerten kann.  
- `buffers`: Die vom Kernel für die Bilddaten angeforderten Puffer. Ein Wert zwischen 4 und 8 ist sinnvoll.  
- `crop-top`, `crop-bottom`, `crop-left`, `crop-right`: Die Anzahl der Pixel, welche an den jeweiligen Rändern übersprungen und nicht ausgewertet werden sollen. Das ist zur Unterdrückung von Bildstörungen und Wandlungsartefakten sinnvoll.  
- `autocrop-luminance-threshold`: Ein Wert zwischen 0 und 255, welcher als Schwellwert beim Überspringen von schwarzen Balken an den Bildrändern verwendet wird. Wird dieser Helligkeitswert innerhalb einer Zeile oder Spalte 5 Mal überschritten, wird das als Ende des schwarzen Balkens interpretiert und die folgenden Zeilen bzw. Spalten an die Auswertung weitergegeben. Zu beachten ist, daß das Finden der schwarzen Balken und die oben eingestellten Bildschirmränder zusammenwirken. Balken links und rechts (4:3-Inhalte auf einem 16:9-Bildschirm) werden ebenfalls erkannt, wenn sie auf beiden Seiten gleich breit und etwa eine Sekunde lang stabil sind. Es wirken immer nur entweder die Balken oben und unten oder die Balken links und rechts. Eine negative Zahl schaltet das Suchen der schwarzen Balken aus (default).

**audio-grab-source**: Der Audio-Grabber über das ALSA-Device der Soundkarte.  

- `name`: Der Instanzenname der Quelle, unter welchem sie mit den eingestellten Parametern in den Programmen verwendet werden kann.  
- `audio-device`: Der Name des geladenen Audio-Grabber-ALSA-Devices. Die Karten- und Gerätenummer hatten wir uns ja oben gemerkt. Der Devicename lautet im Beispiel also `hw:0,0`.  

**timer-source**: Diese Quelle schiebt nur zyklisch eine Prozessorkomponente an ohne selbst Daten zu liefern. Diese müssen in der Prozessorkomponente generiert werden (Beispiele Mood-Light, Weißlicht und Kaminfeuer)

- `name`: Der Instanzenname der Quelle, unter welchem sie mit den eingestellten Parametern in den Programmen verwendet werden kann.  
- `millis`: Die Zeit in Millisekunden zwischen den zyklischen Starts der Prozessorkomponente.

**avg-color-processor**: Berechnet den Farbmittelwert des gesamten Bildes und stellt alle LED auf diese Farbe ein. Das kann verwendet werden wenn die unmittelbare Übertragung der Randfarben auf die LED beim edge-color-processor zu unruhig sein sollte. Außer dem Namen hat diese Komponente keine weiteren Parameter.

- `name`: Der Instanzenname des Prozessors, unter welchem er mit den eingestellten Parametern in den Programmen verwendet werden kann.  

**edge-color-processor**: Bildet die Farben der Bildränder auf die LED ab. Das ist der klassische Ambilight-Effekt.

- `name`: Der Instanzenname des Prozessors, unter welchem er mit den eingestellten Parametern in den Programmen verwendet werden kann.  
- `vtype`: Dient der Anpassung an die Übertragung von 3D-Bildern im Side-by-Side- oder Top-over-Bottom-Format. Ohne diese Anpassung wäre sonst die Darstellung der Randfarben verzerrt.
  * `0` bedeutet "kein 3D". Das Bild wird normal ausgewertet
  * `1` bedeutet "3D im SBS-Format". Es wird nur die linke Bildhälfte ausgewertet und auf die gesamte Bildbreite skaliert.
  * `2` bedeutet "3D im TOB-Format". Es wird nur die obere Bildhälfte ausgewertet und auf die gesamte Bildhöhe skaliert.  
- `box-width`, `box-height`: Die Breite und Höhe des Rechtecks in Pixeln, welches um eine LED herum für die Farbermittlung herangezogen wird. Am Bildrand wird das Rechteck so weit nach innen geschoben, daß es vollständig im Bild liegt. Die LED wird auf den Farbmittelwert dieses Rechtecks gesetzt. Je kleiner das Rechteck um so detaillierter aber auch unruhiger wird der Effekt. Hier sollte man etwas experimentieren, um den an Bildschirmbreite und LED-Anzahl angepaßten optimalen Effekt zu bekommen.

**mood-light-processor**: Erzeugt auch ohne Eingangsdaten ein Mood-Light, indem der komplette HSL-Farbraum dargestellt und langsam durchgeschoben wird.

- `name`: Der Instanzenname des Prozessors, unter welchem er mit den eingestellten Parametern in den Programmen verwendet werden kann.  
- `speed`: Schrittweite, mit welcher der Farbraum durchgeschoben wird. In Verbindung mit dem "millis"-Parameter der Timerquelle ergibt sich so die Geschwindigkeit der Farbänderung.
- `mode`: Legt die Art der Farbdarstellung fest (Standard: `0`)
  * `0` bedeutet es wird ein diagonal über die Ecken verlaufendes Farbband angezeigt
  * `1` bedeutet es wird ein den ganzen Bildschirm umlaufendes Farbband angezeigt
  * `2` bedeutet der ganze LED-Streifen wird in einer Farbe dargestellt, welche langsam das gesamte Spektrum durchläuft

`speed` und `mode` lassen sich im laufenden Betrieb über das [Web-Interface](#web-interface) ändern.

**white-light-processor**: Erzeugt auch ohne Eingangsdaten ein gleichmäßiges weißes Licht, z.B. als Hintergrund- oder Raumbeleuchtung.

- `name`: Der Instanzenname des Prozessors, unter welchem er mit den eingestellten Parametern in den Programmen verwendet werden kann. Er muß `white` enthalten, damit das Web-Interface ihn findet.  
- `temperature`: Die Farbtemperatur in Kelvin von `2000` (Kerzenlicht) bis `6500` (Tageslicht). Standard ist `2700`.

**fire-light-processor**: Erzeugt auch ohne Eingangsdaten ein flackerndes Kaminfeuer mit Glut am unteren und Flammen zum oberen Bildschirmrand.

- `name`: Der Instanzenname des Prozessors, unter welchem er mit den eingestellten Parametern in den Programmen verwendet werden kann. Er muß `fire` enthalten, damit das Web-Interface ihn findet.  
- `intensity`: Wie hoch und lebhaft die Flammen sind, von `0` (ruhige Glut) bis `100`. Standard ist `60`.

**uart-sink**: Gibt die LED-Farben über eine serielle Schnittstelle wie `/dev/ttyUSB0` aus. Ein Mikrocontroller wertet die Daten aus und steuert damit z.B. WS2811-Stripes an.

- `name`: Der Instanzenname der Senke, unter welchem sie mit den eingestellten Parametern in den Programmen verwendet werden kann.  
- `uart-device`: Die serielle Schnittstelle. Standard ist `/dev/ttyUSB0`.
- `uart-baudrate`: Die Baudrate. Standard ist `460800`, möglich sind 115200, 230400, 460800, 500000, 576000, 921600, 1000000 und 1152000.
- Die Parameter `leds-*`, `led-inset-*`, `gamma-*`, `blended-frames`, `overall-brightness`, `intensity-*` und `intensity-min-*` entsprechen denen der `ledstripe-sink`.

**web-processor**: Erzeugt auch ohne Eingangsdaten ein einfarbiges Licht, indem er alle LEDs in der angegeben Farbe leuchten lässt.

- `name`: Der Instanzenname des Prozessors, unter welchem er mit den eingestellten Parametern in den Programmen verwendet werden kann. Er muß `web` enthalten, z.B. `web-light`, damit das Web-Interface ihn findet.  
- `color`: Bestimmt die Start-Farbe der LEDs im hexadezimalen Format RRGGBB (FF0000 ist rot, 00FF00 grün, FFFF00 gelb usw.).

**udp_dnrgb-processor**: Empfängt LED-Farben über das Netzwerk im DNRGB-Format (UDP), z.B. von einem zweiten ambi-tv mit `udp_dnrgb-sink`, und gibt sie an die Senke weiter. Als Quelle dient eine `timer-source`. Pro Timer-Durchlauf wird höchstens ein Paket verarbeitet, `millis` sollte deshalb klein gewählt werden (z.B. `1`). Andere oder unvollständige Pakete werden ignoriert. Die Farben werden nach der LED-Position auf dem Stripe zugeordnet, Sender und Empfänger müssen also die gleiche LED-Nummerierung verwenden.

- `name`: Der Instanzenname des Prozessors, unter welchem er mit den eingestellten Parametern in den Programmen verwendet werden kann.  
- `port`: Der UDP-Port, auf welchem Daten empfangen werden. Standard ist `21324`. Der Port wird bereits beim Programmstart auf allen Netzwerkschnittstellen und ohne Zugriffsschutz geöffnet, er sollte also nur im eigenen Netz erreichbar sein. Auf demselben Rechner kann nur ein Programm den Port belegen, der LED-Simulator verwendet ihn ebenfalls.

In der `ambi-tv.conf` ist ein auskommentiertes Beispiel enthalten.

**audio-processor**: Verarbeitet die erfaßten Audio-Daten mittels FFT und wandelt sie in Farben um.

- `name`: Der Instanzenname des Prozessors, unter welchem er mit den eingestellten Parametern in den Programmen verwendet werden kann.  
- `atype`: Legt die Art und Weise der Verarbeitung der Audiodaten fest.
  * `0` bedeutet "Audio-Spektrum". Das FFT-Ergebnis wird als Farbband um den Bildschirm herum abgebildet. Die tiefen Frequenzen (rot) liegen dabei unten in der Mitte und laufen über das gesamte Farbband um den Bildschirm herum bis oben zu den höchsten Frequenzen (weiß)
  * `1` bedeutet "Audio-Mittelwert". Auch hier wird das Spektrum zunächst auf das Farbspektrum abgebildet. Es wird aber kein Farbband ausgegeben sondern der sich aus allen berechneten Farben ergebende Mittelwert wird auf allen LED gleich ausgegeben. Das ergibt einen nicht so unruhigen Effekt wie das Spektrum.
  * `2` bedeutet "Level-Meter". Es leuchtet ein LED-Band von der unteren zur oberen Mitte des Bildschirms. Dessen Länge ist vom Pegel abhängig. Die Farbe wird mit dem Parameter "levelcolor" festgelegt (s.u.) 
- `levelcolor`: Bestimmt die Farbe des Leuchtbalkens im Modus 2 im hexadezimalen Format RRGGBB (FF0000 ist rot, 00FF00 grün, FFFF00 gelb usw.). Bei einem Wert von 000000 wird statt der vorgegebenen Farbe der Farbwert, welcher auch beim Average-Modus berechnet wurde, verwendet. Dieser wird allerdings auf 100% Helligkeit normiert, da sich hier die Helligkeit aus der Länge des Leuchtbalkens ergibt. In den Modi 0 und 1 wird dieser Wert zwar nicht verwendet, muß aber angegeben werden (kann 000000 sein).
- `peakcolor`: Bestimmt die Farbe des Leuchtbalkens bei Spitzen im Modus 2 im hexadezimalen Format RRGGBB (FF0000 ist rot, 00FF00 grün, FFFF00 gelb usw.).
- `sensitivity`: Legt die prozentuale Verstärkung des Audiosignals vor der Verarbeitung fest. Damit kann das Ergebnis an kleinere oder stärkere Eingangspegel angepaßt werden. Werte zwischen 0 und 1000 sind möglich. 100 entspricht 1:1.
- `smoothing`: Sorgt für eine Glättung des FFT-Ergebnisses um den optischen Effekt zu beruhigen und ein Flackern zu vermeiden. Es stehen drei Glättungsfilter zur Auswahl:
  * `1` bedeutet "Falloff-Filter", welches das Fallen des zugehörigen Pegels einer Gravitationssimulation entsprechend verzögert. Zunächst fällt der Pegel ohne weiteres Signal langsam, dann immer schneller. 
  * `2` bedeutet "Mittelwert-Filter". Dieses mittelt vergangene und aktuelle Pegel und sorgt so für einen verzögerten Pegelabfall.
  * `4` bedeutet "Integrator-Filter". Das addiert die Pegel der Vergangenheit auf und fällt nur langsam ab. Dieses Filter sollte immer aktiviert sein, um die volle LED-Helligkeit zu erreichen.  
Es können mehrere Filter gleichzeitig aktiviert werden indem deren Zahlen addiert werden. `5` würde also z.B. Falloff- und Integrator-Filter gleichzeitig aktivieren. `0` deaktiviert die Glättung komplett. 
- `linear`: Das Ergebnis der FFT ist logarithmisch. Kleinere Ausschläge bei einer bestimmten Frequenz werden also verstärkt dargestellt. Das kann zum optischen Verschwinden der Unterschiede zwischen den einzelnen Frequenzanteilen führen. Mit `1` kann deshalb die Linearisierung aktiviert werden, welche die Anhebung der geringeren Pegel rückgängig macht und für eine bessere Kanaltrennung sorgt. `0` schaltet die Linearisierung aus.

**ledstripe-sink**: Die eigentliche Ansteuerung der LED Stripes.

- `name`: Der Instanzenname der Senke, unter welchem sie mit den eingestellten Parametern in den Programmen verwendet werden kann.  
- `led-device`: Das verwendete Device. Für LPD880x, APA10x bzw. WS280x z.B. `/dev/spidev0.0`. Für einen SK6812- oder WS281x-Stripe z.B. `DMA5` für den DMA-Kanal 5
- `dev-speed-hz`: Die Taktfrequenz für die Datenausgabe. Für LPD880x, APA10x bzw. WS280x z.B. `2500000` (2.5MHz). Für einen SK6812- bzw. WS281x-Stripe sind entweder `400000` oder `800000` möglich, abhängig von der Beschaltung der Chips durch den Stripe-Hersteller. Auf dem Raspberry Pi 4 mußte hier früher ein zu kleiner Wert eingetragen werden, um den falschen Takt auszugleichen. Das ist nicht mehr nötig, es gilt der echte Wert. Der Raspberry Pi 5 wird für WS281x und SK6812 nicht unterstützt.
- `dev-type`: Der angeschlossene LED-Stripe. Gültige Werte sind `LPD880x`, `WS280x`, `APA10x`, `WS281x` und `SK6812`
- `dev-pin`: Nur für WS281x und SK6812. Der GPIO-Pin, an welchem die Daten ausgegeben werden sollen. Standard ist `18`.
- `dev-inverse`: Nur für WS281x und SK6812. Gibt an, ob der Pegelwandler das Ausgangssignal invertiert (`1`, Standard) oder nicht (`0`).
- `dev-color-order`: Gibt an, in welcher Reihenfolge  die Bytes der einzelnen Farben an die LED gesendet werden müssen. "RGB" bedeutet, daß zunächst das Byte für Rot, dann für Grün und zuletzt für Blau gesendet wird. Dieser Parameter ist optional und wird normalerweise automatisch passend zum ausgewählten LED-Typ gesetzt (`GRB` bei LPD880x und SK6812, sonst `RGB`). Viele WS2812B-Stripes benötigen `GRB`. Sind Rot und Grün vertauscht, muß der Wert hier eingetragen werden.
- `leds-top`, `leds-left`, `leds-bottom`, `leds-right`: Beschreibt die LED-Positionen auf den Bildschirmseiten. Die Adressierung der LED beginnt bei 0. Die Adresse einer LED ist also deren Position auf dem Stripe minus 1. Es können sowohl einzelne Indices getrennt mit "," oder auch Bereiche verbunden mit "-" eingetragen werden. Fehlende LED werden mit einem "X" gekennzeichnet. Beispielsweise bedeutet "33-56" "LEDs 34 bis 57", "22-5" bedeutet "LEDs 23 bis 6 absteigend", und "13-0,4X,97-84" bedeutet "LEDs 14 bis 1, dann ein unbelegter Bereich in der Breite von 4 LED und anschließend noch die LEDs 98 bis 85". Die "X" sind vor allem im Bereich des Fernseherfußes oder der Einspeisung sinnvoll um die Positionsberechnung nicht durcheinanderzubringen. Die Aufzählung der LEDs geschieht generell von links nach rechts für die obere und untere Kante und von oben nach unten für die Seitenkanten.
- `led-inset-top`, `led-inset-bottom`, `led-inset-left`, `led-inset-right`: Da die Stripes aufgrund ihrer Struktur nicht an beliebigen Stellen getrennt werden können, kann es an den Ecken vorkommen, daß die Streifen entweder länger oder kürzer als die eigentlichen Bildschirmabmessungen sind. Das kann mit diesen Prozentwerten einkalkuliert werden. So bedeutet z.B. ein Wert von '3.5' daß der Stripe an dieser Kante um 3,5% des Bildbereiches kürzer ist als der Bildbereich, ein Wert von "-1.2" bedeutet einen 1,2% längeren Streifen an dieser Kante.
- `gamma-red`, `gamma-green`, `gamma-blue`: Legt die Gamma-Tabelle für die einzelnen Farben fest. Da die LED-Stripes einen linearen Farbraum umsetzen, ist eine vorherige Gamma-Korrektur für eine farbechte Wiedergabe nötig. Zwar könnten alle Einzelfarben mit dem gleichen Gamma-Wert arbeiten, für eine Anpassung an LED-Toleranzen oder farbige Hintergründe können die Gamma-Werte für jede Farbe separat festgelegt werden um solche Verschiebungen ausgleichen zu können. Werte zwischen 1.6 und 1.8 sind brauchbar, testhalber kann man aber auch Werte zwischen 2.2 und 2.8, welche dem PAL- und NTSC-Farbraum entsprechen würden, ausprobieren.
- `blended-frames`: Zur Beruhigung des Farbeffektes kann man den Prozessor einen gleitenden Mittelwert über mehrere Abtastungen bilden lassen. Damit wird ein Flackern der LED bei schnellen Bildwechseln verhindert. Je mehr Abtastungen einbezogen werden um so sanfter erfolgen die Farbwechsel. Das muß man nach eigenem Geschmack austesten. Ein Wert von `0` oder `1` deaktiviert die Glättung.
- `overall-brightness`: Legt die Gesamthelligkeit der LEDs in Prozent fest. Gültig sind Werte von 0..100.  
- `intensity-red`: Legt die Einzelhelligkeit der roten LEDs in Prozent der Gesamthelligkeit fest. Gültig sind Werte von 0..100.  
- `intensity-green`: Legt die Einzelhelligkeit der grünen LEDs in Prozent der Gesamthelligkeit fest. Gültig sind Werte von 0..100.  
- `intensity-blue`: Legt die Einzelhelligkeit der blauen LEDs in Prozent der Gesamthelligkeit fest. Gültig sind Werte von 0..100.  
- `intensity-min-red`: Legt die Minimalhelligkeit der roten LEDs in Prozent der vollen Helligkeit fest. Gültig sind Werte von 0..100.  
- `intensity-min-green`: Legt die Minimalhelligkeit der grünen LEDs in Prozent der vollen Helligkeit fest. Gültig sind Werte von 0..100.  
- `intensity-min-blue`: Legt die Minimalhelligkeit der blauen LEDs in Prozent der vollen Helligkeit fest. Gültig sind Werte von 0..100.  

**udp_dnrgb-sink**: Sendet die LED-Farben im DNRGB-Format per UDP an einen Empfänger im Netzwerk, z.B. an den LED-Simulator oder ein zweites ambi-tv mit `udp_dnrgb-processor`. Ein Beispiel zeigt die `ambi-tv-udp.conf`.

- `name`: Der Instanzenname der Senke, unter welchem sie mit den eingestellten Parametern in den Programmen verwendet werden kann.  
- `udp-host`: Die IP-Adresse des Empfängers.
- `udp-port`: Der UDP-Port des Empfängers, z.B. `21324`.
- Die Parameter `leds-*`, `led-inset-*`, `gamma-*`, `blended-frames`, `overall-brightness`, `intensity-*` und `intensity-min-*` entsprechen denen der `ledstripe-sink`.

## LED-Simulator

Mit dem Simulator in "ledsim/" läßt sich ambi-tv ohne LED-Stripe und Grabber testen. Er stellt das Bild der ersten Kamera des Rechners über die virtuelle Webcam `/dev/video10` bereit (das Kernelmodul lädt er bei Bedarf per sudo) und zeigt die per UDP auf Port 21324 empfangenen LED-Farben in einem Fenster an. LED-Anzahl und Bildränder liest er aus der `ambi-tv-ledsim.conf`, muß also aus dem Verzeichnis "ledsim" gestartet werden:

    cd ledsim
    pip install -r requirements.txt
    python3 ledsim.py

Danach wird ambi-tv in einer zweiten Konsole aus dem Projektverzeichnis gestartet:

    bin/ambi-tv -f ledsim/ambi-tv-ledsim.conf

## ambi-tv erweitern

Aufgrund der komponentenbasierten Struktur von ambi-tv gestaltet sich die Erstellung eigener Komponenten (Quellen, Prozessoren und Sinks) relativ einfach. Aus der Datei `component.h`, wird ersichtlich, wie man diese in die Verwaltung einfügen kann. Die Komponenten selbst kommen nach `src/components`.

Die Grundidee dabei ist, daß jede Komponente nur eine bestimmte Anzahl Funktionen bedienen muß, welche in einer immer gleichen Struktur mit Funktionspointern zusammengefaßt werden. Ihre Konfiguration erfolgt über den Kommandozeilenmechanismus `int argc, char** argv` welcher es ermöglicht, die komfortable Funktion `getopt_long` für die Parameterauswertung zu verwenden.

Neu geschriebene Komponenten müssen in `registrations.c` durch Hinzufügen zur Liste bekanntgemacht werden.

## Web-Interface

ambi-tv bringt eine eigene Bedienoberfläche mit, die im Browser am PC, Tablet oder Handy unter `http://raspi:8080/` läuft. Dort kann man das Ambilight ein- und ausschalten, den Modus wählen, eine feste Farbe setzen, Farbverlauf und Tempo des Mood-Lights, die Farbtemperatur des Weißlichts und die Intensität des Kaminfeuers einstellen und Helligkeit, Farbabgleich und (falls vorhanden) die Audiowerte verändern. Die Änderungen wirken sofort, werden aber nicht in die Konfigurationsdatei geschrieben. Nach einem Neustart gelten also wieder die Werte von dort.

![Web-Interface mit Mood-Light und Web-Light](doc/webif.png)

Damit Mood-Light, Weißlicht, Kaminfeuer, feste Farbe und Audiowerte erscheinen, müssen die Instanzennamen der Prozessoren `mood`, `white`, `fire`, `web` bzw. `audio-proc` enthalten, die der Senken `led-`, wie in der Beispiel-Konfigurationsdatei.

Der Port wird in der Konfigurationsdatei eingestellt. Ohne Angabe ist es 8080, mit `0` wird das Web-Interface abgeschaltet:

    webif {
        port            8080
    }

Der früher verwendete Port 16384 ist nicht mehr automatisch offen. Ältere Plugins stellt man auf den neuen Port um, oder man startet ambi-tv mit `-s 16384`. Dann funktionieren alle Aufrufe auf beiden Ports. Es gibt keine Anmeldung: Jeder im gleichen Netz kann das Ambilight steuern. Deshalb gehört der Port nicht ins Internet.

### API

*Alle Werte abfragen:*  
`http://raspi:8080/api/status`

Die Antwort ist JSON (hier gekürzt):

    {"api":1,"on":true,"mode":0,"waiting_for":null,
     "modes":[{"id":0,"name":"program_tv_edge_color","title":"Standardmodus","kind":""}, ...],
     "values":{"brightness":100,"gamma-red":1.55,"intensity-red":100,"intensity-min-red":4,"rgb":"FF8000", ...}}

- `on`, `mode`: ob das Ambilight läuft und welcher Modus gewählt ist (auch wenn es gerade aus ist).
- `modes`: alle Programme der Konfigurationsdatei. `title` ist der Kommentar hinter dem Programmnamen, `kind` ist `color` bei Programmen mit fester Farbe, `audio` bei Audioprogrammen, `mood` beim Mood-Light, `white` beim Weißlicht, `fire` beim Kaminfeuer und sonst leer.
- `waiting_for`: Name der Quelle, deren Gerät gerade fehlt (z.B. ein abgezogener Video-Grabber), sonst `null`.
- `values`: nur die Werte, die es mit dieser Konfiguration gibt.

*Werte setzen (GET oder POST), auch mehrere auf einmal:*  
`http://raspi:8080/api/set?mode=3&brightness=80`

- `mode`: Nummer des Programms, `off` zum Ausschalten oder `on` für das zuletzt gewählte Programm
- `brightness`, `intensity-red|green|blue`, `intensity-min-red|green|blue`: 0 ... 100
- `gamma-red|green|blue`: 0.00 ... 9.99
- `rgb`: RRGGBB (hexadezimal)
- `sensitivity`: 0 ... 1000, `smoothing`: 0 ... 7 (Summe aus 1 = Falloff, 2 = Average, 4 = Integral), `linear`: 0 oder 1
- `mood-type`: Farbdarstellung des Mood-Lights, 0 = diagonal, 1 = umlaufend, 2 = einfarbig (wie `mode` beim **mood-light-processor**), `mood-speed`: 0.00 ... 100 (0 = Farben stehen still). Beides gilt für das laufende Mood-Light, sonst für das erste in der Konfigurationsdatei, und nur bis zum nächsten Start von ambi-tv
- `white-temp`: Farbtemperatur des Weißlichts, 2000 ... 6500
- `fire-intensity`: Intensität des Kaminfeuers, 0 ... 100

Die Antwort sieht aus wie bei `/api/status`. Ist ein Wert ungültig, wird nichts verändert und es kommt ein HTTP-Fehler mit einer Begründung, z.B. `{"error":"invalid value","key":"brightness"}`.

### Einzelbefehle

Die Steuerung von ambi-tv über Webinterface funktioniert von jedem beliebigen Gerät mit Web-Client (Browser, wget, curl o.Ä.) aus. Hier eine Beschreibung der Befehle und Parameter für das Webinterface (statt "raspi" die IP des Raspi, statt "port" den in der Konfigurationsdatei eingestellten Port [default 8080] und statt "color" die gewünschten Farben "red", "green" oder "blue" verwenden. "n" wird durch die gewünschten Ziffern ersetzt. Die Kombination mehrerer Parameter in einem Aufruf wird noch nicht unterstützt).
Um einen Wert abzufragen statt ihn zu setzen ist bei dem jeweiligen Aufruf hinter dem "=" nichts einzutragen. In diesem Fall antwortet ambi-tv statt mit "OK" oder "ERR" mit dem für diesen Parameter eingestellten Wert. "http://raspi:port?brightness=" würde dann zum Beispiel bei einer eingestellten Gesamthelligkeit von 90% mit "90" beantwortet werden.

*Konfigurationsdatei auslesen:*  
`http://raspi:port?getconfig`

Aus dieser Datei kann man Anzahl, Anordnung und Namen der implementierten Programme sowie die nach dem Start eingestellten Werte für Helligkeit, Intensität und Gammawert der Farben auslesen. Auch die Einstellungen der Audiokomponenten sind so ermittelbar.

*Modus setzen:*  
`http://raspi:port?mode=n`

Welche Modusnummer welches Programm aufruft und wieviele Modi es gibt, hängt von den Einträgen in der Config-Datei ab. Alle Werte, die größer als der maximal mögliche Modus sind schalten das Ambilight aus. Die Zählung beginnt dabei bei "0" für das erste Programm.

*Gesamthelligkeit setzen (0...100%):*  
`http://raspi:port?brightness=nnn`

*Intensität einer Farbe setzen (0...100%):*  
`http://raspi:port?intensity-color=nnn`

*Gamma-Wert einer Farbe setzen (0.00 ... 9.99):*  
`http://raspi:port?gamma-color=n.nn`

Nicht vergessen: statt "color" die Farben "red", "green" oder "blue" einsetzen.


*Audioempfindlichkeit setzen (0...1000%):*  
`http://raspi:port?sensitivity=nnn`

*Spektrum-Filter setzen (0 - 7):*  
`http://raspi:port?smoothing=n`

*Linear-Modus setzen (0, 1):*  
`http://raspi:port?linear=n`

*Mood-Light: Farbdarstellung setzen (0 - 2):*  
`http://raspi:port?mood-type=n`

*Mood-Light: Geschwindigkeit setzen (0.00 - 100):*  
`http://raspi:port?mood-speed=n.nn`

*Weißlicht: Farbtemperatur setzen (2000 - 6500):*  
`http://raspi:port?white-temp=nnnn`

*Kaminfeuer: Intensität setzen (0 - 100):*  
`http://raspi:port?fire-intensity=nnn`

*Webcolor setzen (hexadezimal):*  
`http://raspi:port?rgb=RRGGBB`

## Home Assistant

Mit der Datei [tools/home-assistant/ambi-tv.yaml](tools/home-assistant/ambi-tv.yaml) erscheint ambi-tv in Home Assistant als Lampe `light.hintergrundlicht`. Sie lässt sich ein- und ausschalten und dimmen, die Programme aus der Konfigurationsdatei stehen als Effekte zur Auswahl. Eine Farbe schaltet auf das Web-Light, eine Farbtemperatur auf das Weißlicht. Beide Programme müssen dafür in der Konfigurationsdatei stehen.

Die Datei neben die "configuration.yaml" kopieren, darin an beiden Stellen `raspi` durch die IP-Adresse des Raspi ersetzen und sie als Package einbinden:

    homeassistant:
      packages:
        ambi_tv: !include ambi-tv.yaml

Danach die Konfiguration prüfen und Home Assistant neu starten. Alle anderen Werte der API lassen sich in Automationen setzen:

    action: script.ambi_tv_setzen
    data:
      query: "mode=on&fire-intensity=80"

Sprachassistenten kennen meist keine Effekte. Deshalb legt die Datei zusätzlich die Schalter "Standardmodus", "Kaminfeuer", "Weißlicht" und "Moodlight" an, z.B. für "Alexa, Kaminfeuer an". Ausschalten führt zurück zum Standardmodus, beim Standardmodus selbst schaltet es das Ambilight aus. Die Schalter suchen die Programme nach ihrem Titel in der Konfigurationsdatei; heißen sie dort anders, muss man den Titel in der YAML-Datei anpassen.

Home Assistant fragt den Zustand alle 10 Sekunden ab. So lange kann es dauern, bis dort eine Änderung aus dem Web-Interface oder vom Receiver sichtbar wird.

## Tools

Für Linux-Receiver mit Neutrino und LUA-Unterstützung liegt in "tools/" ein LUA-Script, mit welchem man ambi-tv vom Receiver aus menügesteuert kontrollieren und parametrieren kann. Dazu "ambi-tv-config_lua.lua" und "ambi-tv-config_lua.cfg" in das Plugin-Verzeichnis kopieren (z.B. "/var/tuxbox/plugins") und die Plugins neu laden. IP-Adresse und Port des Raspi werden im Plugin unter "Netzwerkeinstellungen" eingetragen. Das LUA-Script benötigt ein ambi-tv mit der oben beschriebenen API. So sehen die Menüs aus:

![Menüs des LUA-Plugins](doc/ambi-config.png)
