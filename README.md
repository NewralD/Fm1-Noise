# Brusverk för M-VAVE FM-1

Ett instrument för harsh noise wall och glitch. Byggt på [Dinghy](https://github.com/zvenson/dinghy) (GPL-3.0).

**Status: provkört i simulator, aldrig på en riktig FM-1.** Installation sker på egen risk. Börja med volymen låg.

## Panelen

| Kontroll | Gör |
| --- | --- |
| Vita 1–8 (från F3) | Hacka, Frys, Strimla, Kapa, Krossa, Stopp, Skrik, Ras (håll in) |
| Vita 9–16 | Hacka i åtta längder, lång till kort |
| Svarta 1–6 | Lagren Mur, Grus, Fräs, Skrot, Tjut, Kod av och på |
| Svarta 7–11 | Metallslag, lågt till högt |
| KNOB 1–4 | De fyra värdena på skärmen |
| ALGORITHM / SELECT | Filter / feedback; vrid snabbt för att riva |
| PRESETS | Sju förval |
| MASTER | Volym |
| HOME, ENV, GLO, EDIT, FX, LFO | Sidorna Vägg, Källa, Loop, Filter, Massa, Kaos |
| PLAY | Ljud av och på |
| REC | Lås: glitchtangenterna ligger kvar |
| SEQ | Spela in en slinga av tangenttryck, stäng den, stoppa den |
| ARP | Raseri av och på |
| SEL | Slumpa; håll in för att ångra |
| GLO hållen | Töm looparna |
| OCT− / OCT+ | Tonhöjd |
| SAVE | Spara ljudet till nästa start |

MIDI: noterna 53–79 är tangenterna, CC 20–43 är de 24 värdena i sidornas ordning.

## Bygg

GitHub Actions bygger vid varje push. Filen `brusverk.fwsc` ligger under körningens *Artifacts*. Installera från en dator:

    pip3 install mido python-rtmidi
    python3 tools/fm1_install.py brusverk.fwsc

Räddning: håll OCT− när du slår på.

## Licens

GPL-3.0-only. Se [LICENSING.md](LICENSING.md).
