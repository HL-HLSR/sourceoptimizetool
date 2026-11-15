#include "../include/gh_demo_bridge.h"
/* Compiled as C, x86, independently from the C++ Source DLL. */
typedef char EventSize[(sizeof(SGT_DemoEvent)==368)?1:-1];
typedef char SnapshotSize[(sizeof(SGT_DemoSnapshot)==120)?1:-1];
typedef char HostSize[(sizeof(SGT_DemoHost)==60)?1:-1];
typedef char ApiSize[(sizeof(SGT_DemoAPI)==72)?1:-1];
int sgt_demo_c_abi_contract(void) { return SGT_DEMO_ABI==1u; }
