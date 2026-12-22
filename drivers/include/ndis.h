/* The part of the NDIS 3.0 miniport interface of Windows NT 4.0 that our network drivers use. */
#ifndef NDIS_H
#define NDIS_H
#include "ntppc.h"

enum {
    NDIS_STATUS_MEDIA_CONNECT = 0x4001000B,
    NDIS_STATUS_MEDIA_DISCONNECT = 0x4001000C,
    NDIS_STATUS_ADAPTER_NOT_FOUND = (int)0xC0010006,
    NDIS_STATUS_INVALID_LENGTH = (int)0xC0010014,
    NDIS_STATUS_BUFFER_TOO_SHORT = (int)0xC0010016,
    NDIS_STATUS_INVALID_OID = (int)0xC0010017,
    NDIS_STATUS_UNSUPPORTED_MEDIA = (int)0xC0010019,
};
enum { NDIS_FILTER_DIRECTED = 1, NDIS_FILTER_MULTICAST = 2, NDIS_FILTER_ALL_MULTICAST = 4, NDIS_FILTER_BROADCAST = 8,
       NDIS_FILTER_PROMISCUOUS = 0x20 };
enum { NDIS_ATTRIBUTE_BUS_MASTER = 8, NDIS_INTERFACE_PCI = 5, NDIS_MEDIUM_802_3 = 0 };
enum {
    OID_GEN_SUPPORTED_LIST = 0x10101,
    OID_GEN_HARDWARE_STATUS,
    OID_GEN_MEDIA_SUPPORTED,
    OID_GEN_MEDIA_IN_USE,
    OID_GEN_MAXIMUM_LOOKAHEAD,
    OID_GEN_MAXIMUM_FRAME_SIZE,
    OID_GEN_LINK_SPEED,
    OID_GEN_TRANSMIT_BUFFER_SPACE,
    OID_GEN_RECEIVE_BUFFER_SPACE,
    OID_GEN_TRANSMIT_BLOCK_SIZE,
    OID_GEN_RECEIVE_BLOCK_SIZE,
    OID_GEN_VENDOR_ID,
    OID_GEN_VENDOR_DESCRIPTION,
    OID_GEN_CURRENT_PACKET_FILTER,
    OID_GEN_CURRENT_LOOKAHEAD,
    OID_GEN_DRIVER_VERSION,
    OID_GEN_MAXIMUM_TOTAL_SIZE,
    OID_GEN_PROTOCOL_OPTIONS,
    OID_GEN_MAC_OPTIONS,
    OID_GEN_MEDIA_CONNECT_STATUS,
    OID_GEN_MAXIMUM_SEND_PACKETS,
    OID_GEN_XMIT_OK = 0x20101,
    OID_GEN_RCV_OK,
    OID_GEN_XMIT_ERROR,
    OID_GEN_RCV_ERROR,
    OID_GEN_RCV_NO_BUFFER,
    OID_802_3_PERMANENT_ADDRESS = 0x1010101,
    OID_802_3_CURRENT_ADDRESS,
    OID_802_3_MULTICAST_LIST,
    OID_802_3_MAXIMUM_LIST_SIZE,
    OID_802_3_RCV_ERROR_ALIGNMENT = 0x1020101,
    OID_802_3_XMIT_ONE_COLLISION,
    OID_802_3_XMIT_MORE_COLLISIONS,
};
typedef struct {
    ULONG PhysicalCount, TotalLength;
    MDL *Head, *Tail; /* ... */
} NDIS_PACKET;
typedef struct {
    UCHAR MajorNdisVersion, MinorNdisVersion;
    ULONG Reserved;
    BOOLEAN (*CheckForHang)(void *);
    void (*DisableInterrupt)(void *), (*EnableInterrupt)(void *), (*Halt)(void *), (*HandleInterrupt)(void *);
    NTSTATUS (*Initialize)(NTSTATUS *open_error, ULONG *medium, const ULONG *media, ULONG count, void *miniport, void *config);
    void (*Isr)(BOOLEAN *recognized, BOOLEAN *queue, void *);
    NTSTATUS (*QueryInformation)(void *, ULONG oid, void *buffer, ULONG length, ULONG *written, ULONG *needed);
    void *Reconfigure;
    NTSTATUS (*Reset)(BOOLEAN *addressing_reset, void *);
    NTSTATUS (*Send)(void *, NDIS_PACKET *, ULONG flags);
    NTSTATUS (*SetInformation)(void *, ULONG oid, void *buffer, ULONG length, ULONG *read, ULONG *needed);
    NTSTATUS (*TransferData)(NDIS_PACKET *, ULONG *copied, void *, void *receive_context, ULONG offset, ULONG length);
} NDIS_MINIPORT;
_Static_assert(sizeof(NDIS_MINIPORT) == 60, "NDIS30_MINIPORT_CHARACTERISTICS");
typedef struct { ULONG opaque[24]; } NDIS_TIMER;         /* 88 bytes used */
typedef struct { ULONG opaque[64]; } NDIS_INTERRUPT;     /* NDIS_MINIPORT_INTERRUPT is smaller */

#define NdisInitializeWrapper (*__imp_NdisInitializeWrapper)
NTIMPORT(void, NdisInitializeWrapper, (void **wrapper, DRIVER_OBJECT *, UNICODE_STRING *, void *));
#define NdisTerminateWrapper (*__imp_NdisTerminateWrapper)
NTIMPORT(void, NdisTerminateWrapper, (void *wrapper, void *));
#define NdisMRegisterMiniport (*__imp_NdisMRegisterMiniport)
NTIMPORT(NTSTATUS, NdisMRegisterMiniport, (void *wrapper, NDIS_MINIPORT *, ULONG length));
#define NdisMSetAttributesEx (*__imp_NdisMSetAttributesEx)
NTIMPORT(void, NdisMSetAttributesEx, (void *miniport, void *context, ULONG hang_seconds, ULONG flags, int interface));
#define NdisOpenConfiguration (*__imp_NdisOpenConfiguration)
NTIMPORT(void, NdisOpenConfiguration, (NTSTATUS *, void **handle, void *config));
#define NdisReadNetworkAddress (*__imp_NdisReadNetworkAddress)
NTIMPORT(void, NdisReadNetworkAddress, (NTSTATUS *, void **address, ULONG *length, void *handle));
#define NdisCloseConfiguration (*__imp_NdisCloseConfiguration)
NTIMPORT(void, NdisCloseConfiguration, (void *handle));
#define NdisAllocateMemory (*__imp_NdisAllocateMemory)
NTIMPORT(NTSTATUS, NdisAllocateMemory, (void **, ULONG length, ULONG flags, ULONG highest_low, LONG highest_high));
#define NdisFreeMemory (*__imp_NdisFreeMemory)
NTIMPORT(void, NdisFreeMemory, (void *, ULONG length, ULONG flags));
#define NdisMRegisterInterrupt (*__imp_NdisMRegisterInterrupt)
NTIMPORT(NTSTATUS, NdisMRegisterInterrupt,
         (NDIS_INTERRUPT *, void *miniport, ULONG vector, ULONG level, BOOLEAN isr, BOOLEAN shared, int latched));
#define NdisMDeregisterInterrupt (*__imp_NdisMDeregisterInterrupt)
NTIMPORT(void, NdisMDeregisterInterrupt, (NDIS_INTERRUPT *));
#define NdisMInitializeTimer (*__imp_NdisMInitializeTimer)
NTIMPORT(void, NdisMInitializeTimer,
         (NDIS_TIMER *, void *miniport, void (*)(void *, void *context, void *, void *), void *context));
#define NdisMSetPeriodicTimer (*__imp_NdisMSetPeriodicTimer)
NTIMPORT(void, NdisMSetPeriodicTimer, (NDIS_TIMER *, ULONG milliseconds));
#define NdisMCancelTimer (*__imp_NdisMCancelTimer)
NTIMPORT(void, NdisMCancelTimer, (NDIS_TIMER *, BOOLEAN *cancelled));
#define NdisMIndicateStatus (*__imp_NdisMIndicateStatus)
NTIMPORT(void, NdisMIndicateStatus, (void *miniport, NTSTATUS, void *, ULONG));
#define NdisMIndicateStatusComplete (*__imp_NdisMIndicateStatusComplete)
NTIMPORT(void, NdisMIndicateStatusComplete, (void *miniport));
#define NdisMSendResourcesAvailable (*__imp_NdisMSendResourcesAvailable)
NTIMPORT(void, NdisMSendResourcesAvailable, (void *miniport));
#define EthFilterDprIndicateReceive (*__imp_EthFilterDprIndicateReceive)
NTIMPORT(void, EthFilterDprIndicateReceive, (void *filter, void *context, UCHAR *address, void *header, ULONG header_length,
                                             void *lookahead, ULONG lookahead_length, ULONG packet_length));
#define EthFilterDprIndicateReceiveComplete (*__imp_EthFilterDprIndicateReceiveComplete)
NTIMPORT(void, EthFilterDprIndicateReceiveComplete, (void *filter));

/* The Ethernet filter in NDIS_MINIPORT_BLOCK, checked in the ndis.sys of NT 4.0 (1381) for PowerPC: its NdisM macros for
 * drivers take it from there. */
static inline void *miniport_filter(void *miniport) {
    return *(void **)((char *)miniport + 0xd8);
}
/* The address of a buffer of a packet; NULL when it cannot be mapped. */
static inline void *mdl_address(MDL *mdl) {
    return mdl->MdlFlags & (MDL_MAPPED_TO_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL) ? mdl->MappedSystemVa
                                                                                  : MmMapLockedPages(mdl, KernelMode);
}
#endif
