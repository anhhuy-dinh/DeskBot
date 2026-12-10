// DeskBot stand-ins for the Muse gadget SDK (see muse_compat.h).
#include "muse_compat.h"

// muse_store.cc (C++): the setup-complete marker.
bool muse_store_setup_complete(void);

bool config_setup_complete(void) { return muse_store_setup_complete(); }
