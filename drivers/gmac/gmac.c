/* NDIS 3.0 miniport for the GMAC Ethernet of UniNorth (iMac G3 slot-loading and the other Core99 Power Macs; Ptolemy's
 * --network-gmac), for Windows NT 4.0.
 *
 * Frames are copied between the protocols' memory and DMA buffers of our own, which hold the wire's bytes in order: on a
 * PowerPC in little-endian mode the processor sees them mirrored in each 8 bytes (see device_read32). Interrupts are used
 * when NT gives us one; the timer that watches the cable also polls, so that a machine without one still has a network. */
#include "ndis.h"

enum { RX_COUNT = 64, TX_COUNT = 32, BUFFER = 2048, FRAME = 1514, MULTICAST = 32, RX_OFFSET = 2 };
enum { RINGS = 4096, DMA_BYTES = RINGS + (RX_COUNT + TX_COUNT) * BUFFER, REGISTERS = 0x10000 };
enum { POLL_MS = 10, POLLS_PER_LINK_CHECK = 50 };
enum {
    CONFIG = 0x0004,
    STATUS = 0x000c,
    INTERRUPT_MASK = 0x0010,
    RESET = 0x1010,
    TX_KICK = 0x2000,
    TX_CONFIG = 0x2004,
    TX_RING = 0x2008,
    TX_DONE = 0x2100,
    RX_CONFIG = 0x4000,
    RX_RING = 0x4004,
    RX_KICK = 0x4100,
    RX_BLANKING = 0x4108,
    MAC_PAUSE = 0x6008,
    MAC_TX_MASK = 0x6020,
    MAC_RX_MASK = 0x6024,
    MAC_CONTROL_MASK = 0x6028,
    MAC_TX = 0x6030,
    MAC_RX = 0x6034,
    MAC_CONTROL = 0x6038,
    MAC_XIF = 0x603c,
    MAC_ADDRESS = 0x6080,
    MAC_HASH = 0x60c0,
    MAC_COUNTERS = 0x6100,
    MAC_SEED = 0x6130,
    MIF_FRAME = 0x620c,
    MIF_CONFIG = 0x6210,
    MIF_MASK = 0x6214,
    PCS_DATAPATH = 0x9050,
};
enum { INT_TX_ALL = 2, INT_RX_DONE = 16, INT_RX_FULL = 32, INT_USED = INT_TX_ALL | INT_RX_DONE | INT_RX_FULL };
enum { ENABLE = 1, MAC_TX_FULL_DUPLEX = 6, MAC_RX_PROMISCUOUS = 8, MAC_RX_ALL_GROUPS = 16, MAC_RX_HASH = 32 };
enum { PHY_CONTROL, PHY_STATUS, PHY_ADVERTISE = 4, PHY_PARTNER };
#define DESCRIPTOR_OWN 0x80000000u /* receive: the chip's */
#define DESCRIPTOR_FRAME 0xc0000000u /* transmit: first and last buffer of the frame */

typedef struct {
    void *miniport;
    char *regs, *dma;
    ULONG physical, bus, slot;
    ULONG rx_next, tx_next, tx_done; /* tx counters run freely */
    BOOLEAN tx_full, link, interrupt_on;
    ULONG speed, full_duplex, polls, interrupts;
    ULONG filter, lookahead, groups;
    UCHAR permanent[6], address[6], group[MULTICAST][6];
    ULONG sent, received, send_errors, receive_errors, no_buffer;
    NDIS_TIMER timer;
    NDIS_INTERRUPT interrupt;
    ULONG frame[BUFFER / 4], tx_frame[BUFFER / 4]; /* a received frame at RX_OFFSET; one to send at 0 */
} GMAC;

static ULONG reg(GMAC *g, ULONG at) {
    return device_read32(g->regs, at);
}
static void set(GMAC *g, ULONG at, ULONG value) {
    device_write32(g->regs, at, value);
}
/* TX descriptors at 0 and RX descriptors at 2048 of the DMA memory; then the RX buffers, then the TX ones. */
static ULONG tx_descriptor(ULONG i) {
    return i % TX_COUNT * 16;
}
static ULONG rx_descriptor(ULONG i) {
    return 2048 + i % RX_COUNT * 16;
}
static ULONG rx_buffer(ULONG i) {
    return RINGS + i % RX_COUNT * BUFFER;
}
static ULONG tx_buffer(ULONG i) {
    return RINGS + (RX_COUNT + i % TX_COUNT) * BUFFER;
}

static int phy_access(GMAC *g, ULONG command) {
    set(g, MIF_FRAME, 0x40020000 | command); /* PHY 0: the built-in one */
    for (int i = 0; i < 100; i++) {
        ULONG v = reg(g, MIF_FRAME);
        if (v & 0x10000)
            return v & 0xffff;
        KeStallExecutionProcessor(10);
    }
    return 0;
}
static int phy_read(GMAC *g, ULONG r) {
    return phy_access(g, 2u << 28 | r << 18);
}
static void phy_write(GMAC *g, ULONG r, ULONG value) {
    phy_access(g, 1u << 28 | r << 18 | value);
}

static ULONG address_crc(const UCHAR *address) {
    ULONG crc = ~0u;
    for (int i = 0; i < 6; i++) {
        crc ^= address[i];
        for (int k = 0; k < 8; k++)
            crc = crc >> 1 ^ (crc & 1 ? 0xedb88320 : 0);
    }
    return crc;
}
static void write_filter(GMAC *g) {
    ULONG hash[16], rx = MAC_RX_HASH;
    for (int i = 0; i < 16; i++)
        hash[i] = 0;
    if (g->filter & NDIS_FILTER_MULTICAST)
        for (ULONG i = 0; i < g->groups; i++) {
            ULONG h = address_crc(g->group[i]) >> 24;
            hash[h >> 4] |= 1 << (15 - (h & 15));
        }
    if (g->filter & NDIS_FILTER_ALL_MULTICAST)
        rx |= MAC_RX_ALL_GROUPS;
    if (g->filter & NDIS_FILTER_PROMISCUOUS)
        rx |= MAC_RX_PROMISCUOUS;
    set(g, MAC_RX, 0);
    KeStallExecutionProcessor(20);
    for (int i = 0; i < 16; i++)
        set(g, MAC_HASH + 4 * i, hash[i]);
    set(g, MAC_RX, rx | (g->link ? ENABLE : 0));
}
/* The MAC follows what the PHY negotiated. TRUE when the cable came or went. */
static BOOLEAN check_link(GMAC *g) {
    int common, up;
    phy_read(g, PHY_STATUS); /* the first read tells of a past loss */
    up = (phy_read(g, PHY_STATUS) & 0x24) == 0x24; /* link, negotiation complete */
    if (up == g->link)
        return FALSE;
    g->link = up;
    common = phy_read(g, PHY_ADVERTISE) & phy_read(g, PHY_PARTNER);
    g->speed = common & 0x180 ? 100 : 10;
    g->full_duplex = common & 0x100 || (common & 0x1c0) == 0x40;
    set(g, MAC_TX, 0);
    KeStallExecutionProcessor(20);
    set(g, MAC_XIF, 1 | (g->full_duplex ? 0x20 : 4)); /* output on; full duplex light, or no echo of our own frames */
    set(g, MAC_TX, (g->full_duplex ? MAC_TX_FULL_DUPLEX : 0) | (up ? ENABLE : 0));
    write_filter(g);
    return TRUE;
}

static BOOLEAN stop(GMAC *g) {
    set(g, INTERRUPT_MASK, ~0u);
    set(g, RESET, 3);
    for (int i = 0; i < 1000; i++) {
        if (!(reg(g, RESET) & 3))
            return TRUE;
        KeStallExecutionProcessor(10);
    }
    return FALSE;
}
static void start(GMAC *g) {
    static const USHORT mac[][2] = {
            {0x6040, 0},    {0x6044, 8},    {0x6048, 4},      /* gaps between frames */
            {0x604c, 0x40}, {0x6050, 0x40},                   /* slot time, shortest frame */
            {0x6058, 7},    {0x605c, 4},    {0x6060, 0x10},   /* preamble, jam, attempts */
            {0x6064, 0x8808},                                 /* control frames */
            {0x608c, 0},    {0x6090, 0},    {0x6094, 0},      /* no second address */
            {0x6098, 1},    {0x609c, 0xc200}, {0x60a0, 0x180}, /* pause frames' address */
            {0x60a4, 0},    {0x60a8, 0},    {0x60ac, 0},    {0x60b0, 0}, {0x60b4, 0}, /* no address filter */
    };
    for (ULONG i = 0; i < RINGS; i += 4)
        device_write32(g->dma, i, 0);
    for (ULONG i = 0; i < TX_COUNT; i++)
        device_write32(g->dma, tx_descriptor(i) + 8, g->physical + tx_buffer(i));
    for (ULONG i = 0; i < RX_COUNT; i++) {
        device_write32(g->dma, rx_descriptor(i) + 8, g->physical + rx_buffer(i));
        device_write32(g->dma, rx_descriptor(i), DESCRIPTOR_OWN | BUFFER << 16);
    }
    g->rx_next = g->tx_next = g->tx_done = 0;
    g->tx_full = g->link = FALSE;

    set(g, CONFIG, 1 | 31 << 1 | 31 << 6); /* long bursts */
    set(g, PCS_DATAPATH, 4);               /* the PHY is on the MII */
    set(g, MIF_CONFIG, 0);
    set(g, MIF_MASK, 0xffff);
    set(g, MAC_TX_MASK, 0xffff);
    set(g, MAC_RX_MASK, 0xffff);
    set(g, MAC_CONTROL_MASK, 0xff);
    set(g, MAC_TX, 0);
    set(g, MAC_RX, 0);
    set(g, MAC_CONTROL, 0);
    set(g, MAC_PAUSE, 0x1bf0);
    for (ULONG i = 0; i < sizeof mac / sizeof *mac; i++)
        set(g, mac[i][0], mac[i][1]);
    set(g, 0x6054, 0x2000 << 16 | (FRAME + 4)); /* longest burst and frame */
    set(g, MAC_SEED, (g->address[4] << 8 | g->address[5]) & 0x3ff);
    for (int i = 0; i < 3; i++)
        set(g, MAC_ADDRESS + 4 * i, g->address[4 - 2 * i] << 8 | g->address[5 - 2 * i]);
    for (ULONG at = MAC_COUNTERS; at < MAC_SEED; at += 4)
        set(g, at, 0);

    set(g, TX_RING, g->physical);
    set(g, TX_RING + 4, 0);
    set(g, TX_KICK, 0);
    set(g, TX_CONFIG, ENABLE | 0 << 1 | 0x7ff << 10 | 1 << 21); /* 32 descriptors */
    set(g, RX_RING, g->physical + 2048);
    set(g, RX_RING + 4, 0);
    set(g, RX_BLANKING, 1 | 1 << 12); /* an interrupt for each frame */
    set(g, RX_CONFIG, ENABLE | 1 << 1 | RX_OFFSET << 10 | 7 << 13 | 1 << 24); /* 64 descriptors */
    set(g, RX_KICK, RX_COUNT - 4);
    phy_write(g, PHY_ADVERTISE, 0x1e1);
    phy_write(g, PHY_CONTROL, 0x1200); /* negotiate anew */
    check_link(g);
}

static NTSTATUS gmac_send(void *context, NDIS_PACKET *packet, ULONG flags) {
    GMAC *g = context;
    ULONG length = 0, i = g->tx_next;
    if (!g->link)
        return STATUS_SUCCESS; /* lost, as on a cut cable */
    if (g->tx_next - g->tx_done >= TX_COUNT - 1) {
        g->tx_full = TRUE;
        return STATUS_INSUFFICIENT_RESOURCES; /* NDIS keeps it until NdisMSendResourcesAvailable */
    }
    for (MDL *mdl = packet->Head; mdl; mdl = mdl->Next) {
        void *data = mdl->ByteCount ? mdl_address(mdl) : NULL;
        if (mdl->ByteCount && (!data || mdl->ByteCount > FRAME - length)) {
            g->send_errors++;
            return STATUS_UNSUCCESSFUL;
        }
        if (mdl->ByteCount)
            RtlMoveMemory((char *)g->tx_frame + length, data, mdl->ByteCount);
        length += mdl->ByteCount;
    }
    for (; length < 60; length++)
        ((UCHAR *)g->tx_frame)[length] = 0;
    for (ULONG at = 0; at < length; at += 4)
        *(ULONG *)((ULONG)(g->dma + tx_buffer(i) + at) ^ 4) = __builtin_bswap32(g->tx_frame[at / 4]);
    device_write32(g->dma, tx_descriptor(i) + 4, 0);
    device_write32(g->dma, tx_descriptor(i), DESCRIPTOR_FRAME | length);
    __asm__ volatile("sync" ::: "memory");
    g->tx_next++;
    set(g, TX_KICK, g->tx_next % TX_COUNT);
    g->sent++;
    return STATUS_SUCCESS;
}
static void receive(GMAC *g) {
    void *filter = miniport_filter(g->miniport);
    int count = 0;
    for (; count < RX_COUNT; count++) {
        ULONG d = rx_descriptor(g->rx_next), status = device_read32(g->dma, d), length = status >> 16 & 0x7fff;
        if (status & DESCRIPTOR_OWN)
            break;
        if (device_read32(g->dma, d + 4) & 0x40000000 || length < 14 + 4 || length > FRAME + 4)
            g->receive_errors++;
        else {
            UCHAR *frame = (UCHAR *)g->frame + RX_OFFSET;
            length -= 4; /* the checksum */
            for (ULONG at = 0; at < RX_OFFSET + length; at += 4)
                g->frame[at / 4] = __builtin_bswap32(*(ULONG *)((ULONG)(g->dma + rx_buffer(g->rx_next) + at) ^ 4));
            g->received++;
            if (filter)
                EthFilterDprIndicateReceive(filter, g, frame, frame, 14, frame + 14, length - 14, length - 14);
        }
        device_write32(g->dma, d + 4, 0);
        device_write32(g->dma, d, DESCRIPTOR_OWN | BUFFER << 16);
        g->rx_next = (g->rx_next + 1) % RX_COUNT;
    }
    if (count) {
        __asm__ volatile("sync" ::: "memory");
        set(g, RX_KICK, ((g->rx_next & ~3u) - 4) % RX_COUNT); /* in fours */
        if (filter)
            EthFilterDprIndicateReceiveComplete(filter);
    }
}
static void gmac_handle_interrupt(void *context) {
    GMAC *g = context;
    receive(g);
    g->tx_done += (reg(g, TX_DONE) - g->tx_done) % TX_COUNT;
    if (g->tx_full && g->tx_next - g->tx_done < TX_COUNT / 2) {
        g->tx_full = FALSE;
        NdisMSendResourcesAvailable(g->miniport);
    }
}
/* A received frame is always whole in the lookahead; a protocol may still ask for its data. */
static NTSTATUS gmac_transfer(NDIS_PACKET *packet, ULONG *copied, void *context, void *receive_context, ULONG offset,
                              ULONG length) {
    GMAC *g = context;
    *copied = 0;
    for (MDL *mdl = packet->Head; mdl && length; mdl = mdl->Next) {
        ULONG n = mdl->ByteCount < length ? mdl->ByteCount : length;
        void *data = n ? mdl_address(mdl) : NULL;
        if (!n)
            continue;
        if (!data || 14 + offset + *copied + n > FRAME)
            return STATUS_UNSUCCESSFUL;
        RtlMoveMemory(data, (char *)g->frame + RX_OFFSET + 14 + offset + *copied, n);
        *copied += n;
        length -= n;
    }
    return STATUS_SUCCESS;
}

static void gmac_disable(void *context) {
    set(context, INTERRUPT_MASK, ~0u);
}
static void gmac_enable(void *context) {
    set(context, INTERRUPT_MASK, ~INT_USED);
}
static void gmac_isr(BOOLEAN *recognized, BOOLEAN *queue, void *context) {
    GMAC *g = context;
    *recognized = *queue = !!(reg(context, STATUS) & INT_USED); /* the read clears them */
    if (*queue) {
        g->interrupts++;
        gmac_disable(g); /* NDIS enables again after the DPC */
    }
}
static void gmac_timer(void *a, void *context, void *b, void *c) {
    GMAC *g = context;
    if (!g->interrupts || !(g->polls % 10)) /* until the first interrupt; then in case one was lost */
        gmac_handle_interrupt(g);
    if (++g->polls % POLLS_PER_LINK_CHECK || !check_link(g))
        return;
    NdisMIndicateStatus(g->miniport, g->link ? NDIS_STATUS_MEDIA_CONNECT : NDIS_STATUS_MEDIA_DISCONNECT, NULL, 0);
    NdisMIndicateStatusComplete(g->miniport);
}
static BOOLEAN gmac_check_for_hang(void *context) {
    return FALSE;
}
static NTSTATUS gmac_reset(BOOLEAN *addressing_reset, void *context) {
    GMAC *g = context;
    *addressing_reset = FALSE;
    if (!stop(g))
        return STATUS_UNSUCCESSFUL;
    start(g);
    if (g->interrupt_on)
        gmac_enable(g);
    return STATUS_SUCCESS;
}

static NTSTATUS gmac_query(void *context, ULONG oid, void *buffer, ULONG length, ULONG *written, ULONG *needed) {
    static const ULONG oids[] = {
            OID_GEN_SUPPORTED_LIST, OID_GEN_HARDWARE_STATUS, OID_GEN_MEDIA_SUPPORTED, OID_GEN_MEDIA_IN_USE,
            OID_GEN_MAXIMUM_LOOKAHEAD, OID_GEN_MAXIMUM_FRAME_SIZE, OID_GEN_LINK_SPEED, OID_GEN_TRANSMIT_BUFFER_SPACE,
            OID_GEN_RECEIVE_BUFFER_SPACE, OID_GEN_TRANSMIT_BLOCK_SIZE, OID_GEN_RECEIVE_BLOCK_SIZE, OID_GEN_VENDOR_ID,
            OID_GEN_VENDOR_DESCRIPTION, OID_GEN_CURRENT_PACKET_FILTER, OID_GEN_CURRENT_LOOKAHEAD, OID_GEN_DRIVER_VERSION,
            OID_GEN_MAXIMUM_TOTAL_SIZE, OID_GEN_PROTOCOL_OPTIONS, OID_GEN_MAC_OPTIONS, OID_GEN_MEDIA_CONNECT_STATUS,
            OID_GEN_MAXIMUM_SEND_PACKETS, OID_GEN_XMIT_OK, OID_GEN_RCV_OK, OID_GEN_XMIT_ERROR, OID_GEN_RCV_ERROR,
            OID_GEN_RCV_NO_BUFFER, OID_802_3_PERMANENT_ADDRESS, OID_802_3_CURRENT_ADDRESS, OID_802_3_MULTICAST_LIST,
            OID_802_3_MAXIMUM_LIST_SIZE, OID_802_3_RCV_ERROR_ALIGNMENT, OID_802_3_XMIT_ONE_COLLISION,
            OID_802_3_XMIT_MORE_COLLISIONS,
    };
    static const char name[] = "Power Mac GMAC Ethernet";
    GMAC *g = context;
    ULONG value = 0, size = 4;
    const void *data = &value;
    USHORT version = 0x300;
    switch (oid) {
    case OID_GEN_SUPPORTED_LIST:
        data = oids;
        size = sizeof oids;
        break;
    case OID_GEN_HARDWARE_STATUS: /* ready */
    case OID_802_3_RCV_ERROR_ALIGNMENT:
        break;
    case OID_GEN_MEDIA_SUPPORTED:
    case OID_GEN_MEDIA_IN_USE:
        value = NDIS_MEDIUM_802_3;
        break;
    case OID_GEN_MAXIMUM_LOOKAHEAD:
    case OID_GEN_MAXIMUM_FRAME_SIZE:
        value = FRAME - 14;
        break;
    case OID_GEN_CURRENT_LOOKAHEAD:
        value = g->lookahead;
        break;
    case OID_GEN_MAXIMUM_TOTAL_SIZE:
    case OID_GEN_TRANSMIT_BLOCK_SIZE:
    case OID_GEN_RECEIVE_BLOCK_SIZE:
        value = FRAME;
        break;
    case OID_GEN_LINK_SPEED:
        value = g->speed * 10000; /* in 100 bits per second */
        break;
    case OID_GEN_TRANSMIT_BUFFER_SPACE:
        value = TX_COUNT * FRAME;
        break;
    case OID_GEN_RECEIVE_BUFFER_SPACE:
        value = RX_COUNT * FRAME;
        break;
    case OID_GEN_VENDOR_ID:
        value = g->permanent[0] | g->permanent[1] << 8 | g->permanent[2] << 16;
        break;
    case OID_GEN_VENDOR_DESCRIPTION:
        data = name;
        size = sizeof name;
        break;
    case OID_GEN_CURRENT_PACKET_FILTER:
        value = g->filter;
        break;
    case OID_GEN_DRIVER_VERSION:
        data = &version;
        size = 2;
        break;
    case OID_GEN_MAC_OPTIONS:
        value = 1 | 2 | 4 | 8; /* copy lookahead freely, serialized, transfers do not pend, NDIS does the loopback */
        break;
    case OID_GEN_MEDIA_CONNECT_STATUS:
        value = !g->link;
        break;
    case OID_GEN_MAXIMUM_SEND_PACKETS:
        value = 1;
        break;
    case OID_GEN_XMIT_OK:
        value = g->sent;
        break;
    case OID_GEN_RCV_OK:
        value = g->received;
        break;
    case OID_GEN_XMIT_ERROR:
        value = g->send_errors;
        break;
    case OID_GEN_RCV_ERROR:
        value = g->receive_errors;
        break;
    case OID_GEN_RCV_NO_BUFFER:
        value = g->no_buffer;
        break;
    case OID_802_3_PERMANENT_ADDRESS:
        data = g->permanent;
        size = 6;
        break;
    case OID_802_3_CURRENT_ADDRESS:
        data = g->address;
        size = 6;
        break;
    case OID_802_3_MULTICAST_LIST:
        data = g->group;
        size = g->groups * 6;
        break;
    case OID_802_3_MAXIMUM_LIST_SIZE:
        value = MULTICAST;
        break;
    case OID_802_3_XMIT_ONE_COLLISION:
        value = reg(g, MAC_COUNTERS) & 0xffff;
        break;
    case OID_802_3_XMIT_MORE_COLLISIONS:
        value = reg(g, MAC_COUNTERS + 4) & 0xffff;
        break;
    default:
        return NDIS_STATUS_INVALID_OID;
    }
    if (length < size) {
        *needed = size;
        return NDIS_STATUS_BUFFER_TOO_SHORT;
    }
    if (size)
        RtlMoveMemory(buffer, data, size);
    *written = size;
    return STATUS_SUCCESS;
}
static NTSTATUS gmac_set(void *context, ULONG oid, void *buffer, ULONG length, ULONG *read, ULONG *needed) {
    GMAC *g = context;
    ULONG value = 0;
    if (oid == OID_802_3_MULTICAST_LIST) {
        if (length % 6 || length > sizeof g->group)
            return NDIS_STATUS_INVALID_LENGTH;
        RtlMoveMemory(g->group, buffer, length);
        g->groups = length / 6;
        write_filter(g);
        *read = length;
        return STATUS_SUCCESS;
    }
    if (oid != OID_GEN_CURRENT_PACKET_FILTER && oid != OID_GEN_CURRENT_LOOKAHEAD && oid != OID_GEN_PROTOCOL_OPTIONS)
        return NDIS_STATUS_INVALID_OID;
    if (length < 4) {
        *needed = 4;
        return NDIS_STATUS_INVALID_LENGTH;
    }
    RtlMoveMemory(&value, buffer, 4);
    if (oid == OID_GEN_CURRENT_LOOKAHEAD)
        g->lookahead = value;
    if (oid == OID_GEN_CURRENT_PACKET_FILTER) {
        if (value & ~(NDIS_FILTER_DIRECTED | NDIS_FILTER_MULTICAST | NDIS_FILTER_ALL_MULTICAST | NDIS_FILTER_BROADCAST |
                      NDIS_FILTER_PROMISCUOUS))
            return STATUS_NOT_SUPPORTED;
        g->filter = value;
        write_filter(g);
    }
    *read = 4;
    return STATUS_SUCCESS;
}

static BOOLEAN good_address(const UCHAR *a) {
    return !(a[0] & 1) && (a[0] | a[1] | a[2] | a[3] | a[4] | a[5]);
}
/* The PCI configuration of the first GMAC. Its memory is used at the PCI address: see screamer.c, map_macio(). */
static BOOLEAN find_chip(GMAC *g, ULONG config[16]) {
    for (g->bus = 0; g->bus < 8; g->bus++)
        for (g->slot = 0; g->slot < 32; g->slot++) {
            if (HalGetBusData(PCIConfiguration, g->bus, g->slot, config, 64) != 64)
                continue;
            if (config[0] == 0x0021106b || config[0] == 0x0024106b || config[0] == 0x0032106b) /* UniNorth's, Pangea's */
                return TRUE;
        }
    return FALSE;
}
static void gmac_free(GMAC *g) {
    if (g->dma)
        MmFreeContiguousMemory(g->dma);
    if (g->regs)
        MmUnmapIoSpace(g->regs, REGISTERS);
    NdisFreeMemory(g, sizeof *g, 0);
}
static NTSTATUS gmac_initialize(NTSTATUS *open_error, ULONG *medium, const ULONG *media, ULONG count, void *miniport,
                                void *wrapper_config) {
    ULONG config[16], length = 0, line;
    void *memory, *handle, *override = NULL;
    NTSTATUS status;
    USHORT command;
    GMAC *g;
    for (*medium = 0; *medium < count && media[*medium] != NDIS_MEDIUM_802_3; ++*medium)
        ;
    if (*medium == count)
        return NDIS_STATUS_UNSUPPORTED_MEDIA;
    if (NdisAllocateMemory(&memory, sizeof *g, 0, ~0u, -1))
        return STATUS_INSUFFICIENT_RESOURCES;
    g = memory;
    RtlZeroMemory(g, sizeof *g);
    g->miniport = miniport;
    g->lookahead = FRAME - 14;
    g->speed = 100;
    status = NDIS_STATUS_ADAPTER_NOT_FOUND;
    if (!find_chip(g, config))
        goto fail;
    NdisMSetAttributesEx(miniport, g, 0, NDIS_ATTRIBUTE_BUS_MASTER, NDIS_INTERFACE_PCI);
    command = (USHORT)config[1] | 6; /* memory, bus master */
    HalSetBusDataByOffset(PCIConfiguration, g->bus, g->slot, &command, 4, 2);
    status = STATUS_INSUFFICIENT_RESOURCES;
    g->regs = (*__imp_MmMapIoSpace)(config[4] & ~15u, 0, REGISTERS, FALSE);
    g->dma = (*__imp_MmAllocateContiguousMemory)(DMA_BYTES, 0, 0x7fffffff, 0);
    if (!g->regs || !g->dma)
        goto fail;
    g->physical = MmGetPhysicalAddress(g->dma).LowPart;

    /* The address that the firmware left in the chip, or NetworkAddress in the registry. */
    for (int i = 0; i < 3; i++) {
        ULONG v = reg(g, MAC_ADDRESS + 4 * i);
        g->permanent[4 - 2 * i] = (UCHAR)(v >> 8);
        g->permanent[5 - 2 * i] = (UCHAR)v;
    }
    RtlMoveMemory(g->address, g->permanent, 6);
    NdisOpenConfiguration(&status, &handle, wrapper_config);
    if (NT_SUCCESS(status)) {
        NdisReadNetworkAddress(&status, &override, &length, handle);
        if (NT_SUCCESS(status) && length == 6 && good_address(override))
            RtlMoveMemory(g->address, override, 6);
        NdisCloseConfiguration(handle);
    }
    status = NDIS_STATUS_ADAPTER_NOT_FOUND;
    if (!good_address(g->address) || !stop(g))
        goto fail;
    start(g);
    line = config[15] & 0xff;
    if (line && line != 0xff)
        g->interrupt_on = NT_SUCCESS(NdisMRegisterInterrupt(&g->interrupt, miniport, line, line, TRUE, TRUE, 0));
    NdisMInitializeTimer(&g->timer, miniport, gmac_timer, g);
    NdisMSetPeriodicTimer(&g->timer, POLL_MS);
    if (g->interrupt_on)
        gmac_enable(g);
    return STATUS_SUCCESS;
fail:
    gmac_free(g);
    return status;
}
static void gmac_halt(void *context) {
    GMAC *g = context;
    BOOLEAN cancelled;
    NdisMCancelTimer(&g->timer, &cancelled);
    stop(g);
    if (g->interrupt_on)
        NdisMDeregisterInterrupt(&g->interrupt);
    gmac_free(g);
}

NTSTATUS DriverEntry(DRIVER_OBJECT *driver, UNICODE_STRING *registry_path) {
    NDIS_MINIPORT m;
    void *wrapper;
    NTSTATUS status;
    RtlZeroMemory(&m, sizeof m);
    m.MajorNdisVersion = 3;
    m.CheckForHang = gmac_check_for_hang;
    m.DisableInterrupt = gmac_disable;
    m.EnableInterrupt = gmac_enable;
    m.Halt = gmac_halt;
    m.HandleInterrupt = gmac_handle_interrupt;
    m.Initialize = gmac_initialize;
    m.Isr = gmac_isr;
    m.QueryInformation = gmac_query;
    m.Reset = gmac_reset;
    m.Send = gmac_send;
    m.SetInformation = gmac_set;
    m.TransferData = gmac_transfer;
    NdisInitializeWrapper(&wrapper, driver, registry_path, NULL);
    status = NdisMRegisterMiniport(wrapper, &m, sizeof m);
    if (!NT_SUCCESS(status))
        NdisTerminateWrapper(wrapper, NULL);
    return status;
}
