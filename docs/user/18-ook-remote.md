<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->

# OOK remote controls

On radios with `CONFIG_OOK` ([radios](23-radios.md)) the radio can stand in for a simple 433 MHz remote: a garage
door, a lamp or a relay that uses a fixed code (EV1527, PT2262 or a plain binary code). Rolling-code remotes can't be
copied this way.

## Store a code

1. Open **Tools > OOK remote**.
2. Press OK on an empty memory, or **#** on a stored one, to edit it.
3. Set:
   - **Name**: up to 8 characters.
   - **Frequency**: OK steps through the remote frequencies the radio can transmit on.
   - **Protocol**: EV1527, PT2262 or Binary (Binary also has **Bits**, 1 to 32).
   - **Chip (us)**: the length of the shortest pulse, usually 300 to 450 µs.
   - **Code**: 0 and 1 set the bit under the cursor and move on (2 sets F on PT2262); Up and Down move.
4. Choose **Save**. **Delete** removes a stored memory.

To find a remote's code, record it with an SDR and read the pulses: a long pulse then a short gap is 1, a short pulse
then a long gap is 0.

## Send

Press OK on a memory: the list says PTT sends it. Hold PTT to send. The radio uses its lowest power and stops after
10 seconds; release PTT to send again. Leaving the screen gives PTT back to the channel.

Short-range devices have power and duty-cycle limits that depend on the country. Even the radio's lowest power can be
above them: keep sends short.
