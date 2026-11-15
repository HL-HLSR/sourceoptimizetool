#pragma once
namespace sgt { namespace demo_clock {
// No SDK interface or host callback is retained by the resident native thunk.
// 0: no native engine (offline ABI host); 1: armed; -1: refused exact guard.
int Arm();
void Disarm();
// One diagnostic per segment; never alter the independent .run clock/oracle.
const char* ReadError();
}}
