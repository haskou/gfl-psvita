#ifdef GFLVN_VITA

// Strong C globals read by VitaSDK/newlib at process startup. MAIN allocations
// outside malloc (native services, mappings, stacks) still need their own budget.
extern "C" {
__attribute__((used)) unsigned int _newlib_heap_size_user = 320u * 1024u * 1024u;
__attribute__((used)) unsigned int sceLibcHeapSize = 4u * 1024u * 1024u;
__attribute__((used)) unsigned int sceUserMainThreadStackSize = 2u * 1024u * 1024u;
}
#endif
