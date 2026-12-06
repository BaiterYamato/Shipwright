#include "oot_graphics_services.h"

/* Real provider: publish a resource and deliberately fail its init. */
static ShipNativeStatus SHIP_NATIVE_CALL Init(const ShipNativeRuntime* runtime, void** instance) {
    const ShipOotSnapshotsV1* snapshots = (const ShipOotSnapshotsV1*)runtime->get_service(
        runtime->context, LINKSPAN_OOT_SNAPSHOTS_SERVICE, LINKSPAN_OOT_GRAPHICS_SERVICE_VERSION,
        sizeof(ShipOotSnapshotsV1));
    uint64_t owner = 0, resource = 0;
    const unsigned char bytes[] = { 7, 8, 9, 10 };
    ShipOotSnapshotDescV1 desc = { 0 };
    (void)instance;
    desc.size = sizeof(desc);
    desc.kind = LINKSPAN_OOT_SNAPSHOT_BYTES;
    desc.schema_version = 1;
    desc.byte_count = sizeof(bytes);
    if (!snapshots || snapshots->acquire(runtime, &owner) != SHIP_NATIVE_OK ||
        snapshots->declare_resource(owner, "fixture.partial/frame", &desc, &resource) != SHIP_NATIVE_OK ||
        snapshots->publish(owner, resource, bytes, sizeof(bytes), 1) != SHIP_NATIVE_OK)
        return SHIP_NATIVE_FAILURE;
    return SHIP_NATIVE_FAILURE;
}

static void SHIP_NATIVE_CALL Shutdown(void* instance) { (void)instance; }

SHIP_NATIVE_EXPORT const ShipNativeDescriptor* SHIP_NATIVE_CALL ShipNative_Query(void) {
    static const ShipNativeDescriptor descriptor = { sizeof(ShipNativeDescriptor), SHIP_NATIVE_ABI_MAJOR, 2u,
                                                      Init, Shutdown };
    return &descriptor;
}
