# VARA HF 4.9.3 and VARA FM 4.4.3: behaviours observed on the air

Addendum to *VARA HF & VARA FM Air Interface* and *VARA HF & VARA FM Host Network Interface*. It records what the original programs do in
the situations below, as seen by the interoperability bench of opennmsmodem against VARA HF 4.9.3 and VARA FM 4.4.3 under Wine. It adds to the
two specifications and changes nothing in them. Spanish version: `VARA_Observed_Behaviours_ES.md`.

## 1. HF: two data frames in one turn

- After more than five consecutive `ACK STAY` answers (control code 1) the sender may put two data frames in one turn. There is no field that
  announces it: the receiver finds the second frame by searching after the first.
- When the second frame is not decoded, VARA stays silent for that turn. A later `ACK REQ` (control code 12 or 13) is answered with the stale
  code of the first frame, `ACK STAY`, so the sender cannot tell which frame was lost.
- opennmsmodem therefore sends two frames only while the SNR reported by the peer exceeds the threshold of the current level by 30 dB (the
  thresholds are those of Table 5 of the Air Interface specification), and one frame otherwise.
- Control code 43 is shared by `REJECT` and by the third reply of the 2750 Hz mode; the context decides which one it is.

## 2. FM: lead-in of control frames

- The lead-in of a control frame is 28 rows at most. The receiver reports the rows it needed (lead reports, section 13 of the Air Interface
  specification) and the sender may shorten the next lead-in down to one row.
- VARA FM gives up after about four `ACK REQ` that get no answer and reports `DISCONNECTED`. A short lead-in that the peer lost is therefore
  not repeated short: the third identical control frame, and every `ACK REQ`, goes with the full 28 rows, and so do the data frames that follow
  an unacknowledged transmission.

## 3. Data port

- VARA FM can accept a whole write on the data port, report an empty queue (`BUFFER 0`) right after it and then never send it (344 bytes in some
  runs, 12000 bytes once). The peer's stream skips exactly that write. A host that needs every byte must compare what arrives with what it sent.

## 4. Speed

- The sender does not choose the speed: each VARA decides it from the SNR it measures and may skip levels in both directions, so a link may never
  report some levels of its mode.
- On a virtual audio cable between two Wine processes the SNR does not go beyond about 38 dB. The highest FM wide levels are not reached there.
- Under noise that VARA cannot decode, it ignores the replies of the other station as well, and the link drops. That is a property of the
  channel, not a failure of either modem.
