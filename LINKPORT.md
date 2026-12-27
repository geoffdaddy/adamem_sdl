# Linking two ADAMEm machines (CVOS serial link)

`-link` gives ADAMEm the serial hardware that CVOS's `NET`, `SEND` and `RECV`
commands use, and carries the bytes over TCP, so two PCs can talk.

## Two PCs

On the first PC (it waits for the other):

    adamem_link -cv -link listen:4711 CVOSKT13_FIX.ROM

On the second PC (use the first PC's IP address):

    adamem_link -cv -link 192.168.1.20:4711 CVOSKT13_FIX.ROM

Allow the program through the firewall on the listening PC. The two sides
connect on their own, in either starting order.

In the CVOS shell, pick the same kind of link or any other (they all share the
one TCP stream): `NET UART`, `NET BB` or `NET CP`. Then type `RECV` on one PC
and, within about 4 seconds, `SEND HELLO` on the other.

Over the internet the listening side needs the port forwarded. There is no
password or encryption: anyone who can reach the port can send bytes to the
emulated machine, so close it when you are done.

## With the menu version

Choose **Hardware > CVOS link to another PC...**. Pick *Wait* on one PC and
*Connect* on the other, with the same port, and press OK. It takes effect at
once and is remembered. Open the window again to see whether it has connected.
The kind of link (`NET UART`, `NET BB`, `NET CP`) is still chosen inside CVOS.

## More than two machines

The waiting side accepts up to three others. What it sends reaches all of them;
what they send reaches only the waiting side, one whole packet at a time. A
four player program therefore makes the waiting machine the host
(see `build/netgame4.asm`). This is a feature of the emulator: real consoles
would need a serial port each, or a shared bus with turns.

## Options

| Spec | Meaning |
|---|---|
| `-link listen:PORT` | Wait for the others (up to three) |
| `-link HOST:PORT` | Connect to it, retrying every 2 seconds |
| `-link loop` | Loopback plug: TX wired to RX, for `NETTEST` |
| `-link off` | No link hardware (the default) |

## What is emulated

* A 16550 UART at ports `10H-17H`, including its internal loopback. Its baud
  divisor is ignored.
* The bit-bang latch at `18H` and the player 2 controller cable (pin 8 out,
  pin 6 in), as 9600 baud 8N1 timed in Z80 cycles. A program whose delay loops
  are far from 9600 baud gets no data through.
* Cable bytes are only delivered while the program has the video interrupt off,
  so the controller scan does not swallow them.
* A byte not read within half a second is lost.

`NETTEST` passes only with `-link loop`. With a real link, `BB` and `CP` tests
report failure, as they would without the loopback plug.

Electrical matters are not emulated: ground, noise, idle-line glitches. A link
that works here still needs testing on real consoles.

## Building

`Makefile.SDL` and `build_msvc.bat` include `LinkPort.c`.
