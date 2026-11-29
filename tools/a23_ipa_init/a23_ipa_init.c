#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <net/if.h>

#define RMNET_IOCTL_EXTENDED 0x000089FD

enum rmnet_ioctl_extended_cmds_e {
    RMNET_IOCTL_GET_SUPPORTED_FEATURES = 0x0000,
    RMNET_IOCTL_SET_MRU = 0x0001,
    RMNET_IOCTL_GET_MRU = 0x0002,
    RMNET_IOCTL_GET_EPID = 0x0003,
    RMNET_IOCTL_GET_DRIVER_NAME = 0x0004,
    RMNET_IOCTL_ADD_MUX_CHANNEL = 0x0005,
    RMNET_IOCTL_SET_EGRESS_DATA_FORMAT = 0x0006,
    RMNET_IOCTL_SET_INGRESS_DATA_FORMAT = 0x0007,
};

#define RMNET_IOCTL_EGRESS_FORMAT_MAP          (1U << 1)
#define RMNET_IOCTL_EGRESS_FORMAT_AGGREGATION  (1U << 2)
#define RMNET_IOCTL_EGRESS_FORMAT_MUXING       (1U << 3)
#define RMNET_IOCTL_EGRESS_FORMAT_CHECKSUM     (1U << 4)

#define RMNET_IOCTL_INGRESS_FORMAT_MAP           (1U << 1)
#define RMNET_IOCTL_INGRESS_FORMAT_DEAGGREGATION (1U << 2)
#define RMNET_IOCTL_INGRESS_FORMAT_DEMUXING      (1U << 3)
#define RMNET_IOCTL_INGRESS_FORMAT_CHECKSUM      (1U << 4)
#define RMNET_IOCTL_INGRESS_FORMAT_AGG_DATA      (1U << 5)

struct rmnet_ioctl_extended_s {
    uint32_t extended_ioctl;
    union {
        uint32_t data;
        int8_t if_name[IFNAMSIZ];
        struct {
            uint32_t mux_id;
            int8_t vnd_name[IFNAMSIZ];
        } rmnet_mux_val;
        struct {
            uint8_t agg_size;
            uint8_t agg_count;
            uint8_t agg_time;
        } rmnet_agg_params;
        uint8_t pad[64];
    } u;
};

static int do_ext_ioctl(int fd, const char *ifname, struct rmnet_ioctl_extended_s *ext) {
    struct ifreq ifr;
    memset(&ifr, 0, sizeof(ifr));
    strncpy(ifr.ifr_name, ifname, IFNAMSIZ - 1);
    ifr.ifr_ifru.ifru_data = (void *)ext;
    return ioctl(fd, RMNET_IOCTL_EXTENDED, &ifr);
}

int main(int argc, char **argv) {
    const char *ifname = "rmnet_ipa0";
    int do_init = 0;
    uint32_t egr = RMNET_IOCTL_EGRESS_FORMAT_MAP | RMNET_IOCTL_EGRESS_FORMAT_MUXING;
    uint32_t ing = RMNET_IOCTL_INGRESS_FORMAT_MAP | RMNET_IOCTL_INGRESS_FORMAT_DEMUXING;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--init") == 0) do_init = 1;
        else if (strcmp(argv[i], "--egr") == 0 && i + 1 < argc) egr = strtoul(argv[++i], NULL, 0);
        else if (strcmp(argv[i], "--ing") == 0 && i + 1 < argc) ing = strtoul(argv[++i], NULL, 0);
        else if (argv[i][0] != '-') ifname = argv[i];
    }

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        perror("socket");
        return 1;
    }

    struct rmnet_ioctl_extended_s ext;

    memset(&ext, 0, sizeof(ext));
    ext.extended_ioctl = RMNET_IOCTL_GET_DRIVER_NAME;
    if (do_ext_ioctl(fd, ifname, &ext) == 0)
        printf("[%s] driver_name: '%.*s'\n", ifname, IFNAMSIZ, ext.u.if_name);
    else
        printf("[%s] GET_DRIVER_NAME err: %d (%s)\n", ifname, errno, strerror(errno));

    memset(&ext, 0, sizeof(ext));
    ext.extended_ioctl = RMNET_IOCTL_GET_EPID;
    if (do_ext_ioctl(fd, ifname, &ext) == 0)
        printf("[%s] epid: %u (0x%x)\n", ifname, ext.u.data, ext.u.data);
    else
        printf("[%s] GET_EPID err: %d (%s)\n", ifname, errno, strerror(errno));

    memset(&ext, 0, sizeof(ext));
    ext.extended_ioctl = RMNET_IOCTL_GET_SUPPORTED_FEATURES;
    if (do_ext_ioctl(fd, ifname, &ext) == 0)
        printf("[%s] features: 0x%08x\n", ifname, ext.u.data);
    else
        printf("[%s] GET_SUPPORTED_FEATURES err: %d (%s)\n", ifname, errno, strerror(errno));

    if (do_init) {
        memset(&ext, 0, sizeof(ext));
        ext.extended_ioctl = RMNET_IOCTL_SET_EGRESS_DATA_FORMAT;
        ext.u.data = egr;
        if (do_ext_ioctl(fd, ifname, &ext) == 0)
            printf("[%s] SET_EGRESS_DATA_FORMAT(0x%x): OK\n", ifname, egr);
        else
            printf("[%s] SET_EGRESS_DATA_FORMAT(0x%x) err: %d (%s)\n", ifname, egr, errno, strerror(errno));

        memset(&ext, 0, sizeof(ext));
        ext.extended_ioctl = RMNET_IOCTL_SET_INGRESS_DATA_FORMAT;
        ext.u.data = ing;
        if (do_ext_ioctl(fd, ifname, &ext) == 0)
            printf("[%s] SET_INGRESS_DATA_FORMAT(0x%x): OK\n", ifname, ing);
        else
            printf("[%s] SET_INGRESS_DATA_FORMAT(0x%x) err: %d (%s)\n", ifname, ing, errno, strerror(errno));
    }

    close(fd);
    return 0;
}
