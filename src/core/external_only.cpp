#include "hybrid.h"

// Standalone builds never load the optional in-process component.
namespace hybrid
{
    bool Inject() { return false; }
    bool Active() { return false; }
    void Detach() {}
    bool Call(int, uintptr_t, uintptr_t, double, double, double, uintptr_t&, int)
    {
        return false;
    }
}
