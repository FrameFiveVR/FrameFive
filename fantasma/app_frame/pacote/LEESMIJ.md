# FrameFive 1.0.0 (beta)

Speel de PS VR2-games van je eigen PS5 op je Steam Frame. Gemaakt door **FrameFiveVR**.

> **Dit is een beta. Gebruik op eigen risico.** Het programma draait op een PS5 die homebrew kan starten. Een game of de console kan vastlopen. Maak eerst een back-up van je saves en houd de PS5 van PSN af.
> FrameFive is geen product van Valve, Sony of Meta. Meld problemen hier.

English: see README.md in the source or on the project page.

## Wat heb je nodig
- Een Steam Frame.
- Een PS5 die zelf al payloads (ELF-bestanden) kan laden. FrameFive doet de jailbreak niet. Getest op firmware 9.60; andere versies zijn niet getest.
- Je eigen PS VR2-games, op de PS5 geinstalleerd.
- Goede wifi: de PS5 liefst met een netwerkkabel, de Frame op 5 of 6 GHz.

## Installeren op de Frame
Met FrameDrop (Windows): pak `FrameFive-1.0.0.zip` uit en voeg de map `FrameFive` toe. Vraagt FrameDrop welk programma het moet starten, kies dan `framefive`.

Open daarna een keer de firewall, in Konsole op de Frame:

    sudo firewall-cmd --permanent --add-port=47360/tcp --add-port=47360/udp --add-port=47361/tcp --add-port=47362/tcp
    sudo firewall-cmd --reload

Terugzetten: hetzelfde met `--remove-port` in plaats van `--add-port`.

Bij de eerste start zet FrameFive zijn eigen plaatjes in je Steam-bibliotheek. Je ziet ze nadat je de Frame opnieuw hebt gestart. Plaatjes die je zelf hebt gekozen, blijven staan.

## Spelen
1. Sluit alle games op de PS5 en wacht 1 minuut.
2. Laad `FrameFive-1.0.0.elf` (los te downloaden, naast deze zip) met je eigen payload-loader, bijvoorbeeld Payload Manager. De tv toont "FrameFive 1.0.0 is klaar". De elf heeft een eigen nummer en verandert alleen als er iets aan de PS5-kant nieuw is. Is hij te oud, dan zegt de app dat.
3. Start FrameFive op de Frame. Hij vindt de PS5 vanzelf en toont je VR-games.
4. Kies een game.

De ELF laad je opnieuw als de PS5 uit is geweest of opnieuw is gestart. Na rustmodus hoeft dat niet. Laad hem nooit vlak nadat je een game sloot.

## Knoppen
| Steam Frame | PlayStation |
|---|---|
| Rechts A, B | Kruis, Rondje |
| Rechts X, Y | Vierkant, Driehoek |
| D-pad omlaag, omhoog | Vierkant, Driehoek |
| D-pad links | Create |
| Menu (rechts) | Options; 1 seconde vasthouden: centreren of kalibreren |
| Trekkers | L2, R2 |
| Grip of bumper | L1, R1 |
| Sticks indrukken | L3, R3 |
| View (links) | FrameFive-menu; 1 seconde vasthouden: centreren |

Voelt richten onnatuurlijk? Instellingen, Besturing, **Richthoek**.

## Bekende beperkingen
- **Sluit elk menu en elke melding op de tv voordat je een spel start.** Staat er een PS5-menu open, dan kan een spel zwart blijven of mis je je handen. FrameFive vangt dit op, maar misschien niet bij elk spel. Gebeurt het toch? Sluit het menu en start het spel opnieuw.
- Alleen via wifi.
- De PS5 speelt het geluid ook op de tv af. Zet de tv of soundbar op stil; de headset houdt gewoon geluid.
- Korte haperingen door wifi komen voor. Instellingen, Wifi, **Wifi ontlasten** maakt de beelden kleiner. Uit is het scherpst; probeer eerst Licht.
- Wordt het beeld af en toe een halve seconde helemaal zwart? Dan denkt de Steam Frame dat je hem afzet. Kies op de Frame bij VR Settings, Startup / Shutdown, **Presence Sensor** voor high sensitivity. Staat die keuze er niet, werk de Frame dan eerst bij.
- Na lang spelen kan de PS5 trager worden. Herstart hem dan.
- Wel geluid maar geen beeld: de beelddecoder van de Frame kan vastzitten. FrameFive blijft het proberen en meldt het; de Frame herstarten helpt.
- PS VR1-games zijn nog niet getest.
- Geen updates vanuit de app.

## Een probleem melden
1. In FrameFive: Instellingen, Probleem melden, **Logbestand maken**. Doe dit het liefst meteen, terwijl de PS5 nog verbonden is.
2. De app zet alles in een bestand: `FrameFive-logs/report-(datum).txt` in je thuismap op de Frame. Je opent die map in de bureaubladmodus, of vanaf een Windows-pc met WinSCP (SFTP, host `frame`, gebruiker `steamos`, ontwikkelaarsmodus aan).
3. Maak een melding (issue) op de GitHub-pagina, schrijf wat er gebeurde en sleep dat bestand erin.

Er wordt niets vanzelf verstuurd. In het bestand staan de logs van de app en de PS5, zonder je netwerkadressen. Meldingen op GitHub zijn openbaar.

## Goed om te weten
- FrameFive is een gratis hobbyproject, zonder garantie en zonder belofte van hulp of updates. Gebruik is op eigen risico.
- Het is bedoeld voor games die je zelf bezit, op je eigen PS5. Wij steunen geen piraterij. Er zitten geen games, Sony-bestanden of sleutels in en we helpen niet om eraan te komen.
- FrameFive jailbreakt niets. Een aangepaste console kan zijn garantie verliezen of online geblokkeerd worden. Wat mag, verschilt per land.
- Word je misselijk of duizelig, stop dan. Houd de ruimte om je heen vrij.
- Geen product van Sony, Valve, Meta of LPZ.

## Weghalen
Verwijder de map op de Frame. Op de PS5 stopt alles na een herstart; de map `/data/nexovr` mag je wissen.

## Licentie en credits
FrameFive is gemaakt door FrameFiveVR. Het is een aangepaste versie voor de Steam Frame, **Based on NexoVR by LPZ** (https://github.com/Lilpez/NexoVR).
Gemaakt met hulp van Claude.

GPL-3.0-or-later, met de extra voorwaarden in NOTICE.md. De broncode staat bij dezelfde uitgave: `FrameFive-1.0.0-source.tar.gz`.
Delen van de Frame-ondersteuning volgen OpenLink (AleStoCactus/openlink-steamframe, GPL-3.0). Lettertype: Roboto (Apache-2.0).
stb_truetype en stb_image (publiek domein), OpenXR-loader van Khronos (Apache-2.0), jsoncpp (MIT).
