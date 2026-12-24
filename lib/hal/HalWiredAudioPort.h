#pragma once

// The USB-C port as an earphone jack. On most boards the USB host library does all of it and these do nothing. On the
// Metalio E-Ink4-Plus the port has to be switched to the OTG controller (ANA_SW), and the earphones powered from the
// battery through the CX25601N charger's boost output.
//
// The boost runs only while no charger, computer or powered splitter supplies the port. It stops when no earphones
// have answered for a minute, when the reader sleeps, and at start-up, as the charger keeps its registers across a
// restart of the ESP32.
namespace wiredport {

void begin();                       // before the USB host starts, and again on each play
void tick(bool deviceConnected);    // regularly while the USB host runs
void release();                     // sleep: boost off, port back to serial and charging
void recoverAtBoot();               // clears a boost left on by a crash or restart
bool boosting();                    // the port's 5 V is the reader's own

}  // namespace wiredport
