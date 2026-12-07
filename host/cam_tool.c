#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/usb/IOUSBLib.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define TARGET_VID 0x0219
#define TARGET_PID 0x3280
#define TARGET_IFACE 4
#define TARGET_EP_IN 0x81
#define TARGET_EP_OUT 0x01
#define USB_TIMEOUT_MS 5000
#define USB_TIMEOUT_EXEC_MS 35000

#define EXPECTED_SDK_SHA256 "ede29dfd399e88d409b383d5daf124ae3a9e04280f2b8f4a5455c999fe61583a"
#define CACHE_WB_ADDR     0x0201a784u
#define ICACHE_INV_ADDR   0x0201a740u
#define SPI_READ_LOAD     0x021f8000u
#define SCRATCH_XFER_ADDR 0x021fa000u
#define SAFE_RAM_START    0x021d6000u
#define SAFE_RAM_END      0x021fc000u

static const uint8_t EXPECTED_CFG[32] = {
    0x09, 0x02, 0x20, 0x00, 0x01, 0x01, 0x00, 0x80,
    0x32, 0x09, 0x04, 0x04, 0x00, 0x02, 0x08, 0x06,
    0x50, 0x00, 0x07, 0x05, 0x81, 0x02, 0x00, 0x02,
    0x01, 0x07, 0x05, 0x01, 0x02, 0x00, 0x02, 0x01
};

static const uint8_t CDB_INQUIRY[6] = {0x12, 0x00, 0x00, 0x00, 0x24, 0x00};

static uint32_t read_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void write_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xff);
    p[1] = (uint8_t)((v >> 8) & 0xff);
    p[2] = (uint8_t)((v >> 16) & 0xff);
    p[3] = (uint8_t)((v >> 24) & 0xff);
}

static void sha256_hex(const uint8_t *buf, size_t len, char out[65]) {
    uint8_t digest[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(buf, (CC_LONG)len, digest);
    for (size_t i = 0; i < CC_SHA256_DIGEST_LENGTH; i++) {
        snprintf(out + i * 2, 3, "%02x", digest[i]);
    }
    out[64] = '\0';
}

static void make_cd_cdb(uint32_t handler, uint32_t addr, uint32_t cb, uint32_t param24, uint8_t cdb[16]) {
    cdb[0] = 0xcd;
    write_le32(cdb + 1, handler);
    write_le32(cdb + 5, addr);
    write_le32(cdb + 9, cb);
    cdb[13] = (uint8_t)(param24 & 0xff);
    cdb[14] = (uint8_t)((param24 >> 8) & 0xff);
    cdb[15] = (uint8_t)((param24 >> 16) & 0xff);
}

static IOReturn find_single_camera_device(IOUSBDeviceInterface320 ***out_dev) {
    *out_dev = NULL;
    CFMutableDictionaryRef matching = IOServiceMatching(kIOUSBDeviceClassName);
    if (!matching) return kIOReturnNoMemory;

    io_iterator_t iter = 0;
    IOReturn kr = IOServiceGetMatchingServices(kIOMainPortDefault, matching, &iter);
    if (kr != kIOReturnSuccess) return kr;

    int match_count = 0;
    IOUSBDeviceInterface320 **found = NULL;
    io_service_t svc;
    while ((svc = IOIteratorNext(iter))) {
        IOCFPlugInInterface **plug = NULL;
        SInt32 score = 0;
        if (IOCreatePlugInInterfaceForService(svc, kIOUSBDeviceUserClientTypeID, kIOCFPlugInInterfaceID, &plug, &score) == kIOReturnSuccess && plug) {
            IOUSBDeviceInterface320 **dev = NULL;
            if ((*plug)->QueryInterface(plug, CFUUIDGetUUIDBytes(kIOUSBDeviceInterfaceID320), (LPVOID *)&dev) == S_OK && dev) {
                UInt16 vid = 0, pid = 0;
                (*dev)->GetDeviceVendor(dev, &vid);
                (*dev)->GetDeviceProduct(dev, &pid);
                if (vid == TARGET_VID && pid == TARGET_PID) {
                    match_count++;
                    if (match_count == 1) found = dev;
                    else (*dev)->Release(dev);
                } else {
                    (*dev)->Release(dev);
                }
            }
            (*plug)->Release(plug);
        }
        IOObjectRelease(svc);
    }
    IOObjectRelease(iter);

    if (match_count != 1 || !found) {
        if (found) (*found)->Release(found);
        fprintf(stderr, "Expected 1 device %04x:%04x, found %d\n", TARGET_VID, TARGET_PID, match_count);
        return kIOReturnNotFound;
    }

    UInt8 num_cfg = 0;
    (*found)->GetNumberOfConfigurations(found, &num_cfg);
    IOUSBConfigurationDescriptorPtr cfg = NULL;
    kr = (num_cfg >= 1) ? (*found)->GetConfigurationDescriptorPtr(found, 0, &cfg) : kIOReturnBadArgument;
    if (kr != kIOReturnSuccess || !cfg) {
        (*found)->Release(found);
        return kIOReturnError;
    }
    UInt16 total = USBToHostWord(cfg->wTotalLength);
    if (total != sizeof(EXPECTED_CFG) || memcmp(cfg, EXPECTED_CFG, sizeof(EXPECTED_CFG)) != 0) {
        fprintf(stderr, "USB configuration descriptor mismatch\n");
        (*found)->Release(found);
        return kIOReturnBadArgument;
    }
    *out_dev = found;
    return kIOReturnSuccess;
}

static IOReturn open_interface_4(IOUSBDeviceInterface320 **dev, IOUSBInterfaceInterface300 ***out_iface,
                                  UInt8 *out_pipe_in, UInt8 *out_pipe_out) {
    *out_iface = NULL;
    *out_pipe_in = 0;
    *out_pipe_out = 0;

    UInt8 active_cfg = 0;
    if ((*dev)->GetConfiguration(dev, &active_cfg) != kIOReturnSuccess || active_cfg != 1) {
        IOReturn ckr = (*dev)->SetConfiguration(dev, 1);
        if (ckr != kIOReturnSuccess) return ckr;
    }

    IOUSBFindInterfaceRequest req = {
        .bInterfaceClass = kIOUSBFindInterfaceDontCare,
        .bInterfaceSubClass = kIOUSBFindInterfaceDontCare,
        .bInterfaceProtocol = kIOUSBFindInterfaceDontCare,
        .bAlternateSetting = kIOUSBFindInterfaceDontCare
    };
    io_iterator_t iter = 0;
    IOReturn kr = (*dev)->CreateInterfaceIterator(dev, &req, &iter);
    if (kr != kIOReturnSuccess) return kr;

    io_service_t isvc;
    while ((isvc = IOIteratorNext(iter))) {
        IOCFPlugInInterface **plug = NULL;
        SInt32 score = 0;
        if (IOCreatePlugInInterfaceForService(isvc, kIOUSBInterfaceUserClientTypeID, kIOCFPlugInInterfaceID, &plug, &score) == kIOReturnSuccess && plug) {
            IOUSBInterfaceInterface300 **iface = NULL;
            if ((*plug)->QueryInterface(plug, CFUUIDGetUUIDBytes(kIOUSBInterfaceInterfaceID300), (LPVOID *)&iface) == S_OK && iface) {
                UInt8 ifnum = 0xff;
                (*iface)->GetInterfaceNumber(iface, &ifnum);
                if (ifnum == TARGET_IFACE) {
                    kr = (*iface)->USBInterfaceOpen(iface);
                    if (kr != kIOReturnSuccess) {
                        (*iface)->Release(iface);
                        (*plug)->Release(plug);
                        IOObjectRelease(isvc);
                        IOObjectRelease(iter);
                        return kr;
                    }
                    UInt8 num_eps = 0;
                    (*iface)->GetNumEndpoints(iface, &num_eps);
                    for (UInt8 p = 1; p <= num_eps; p++) {
                        UInt8 dir = 0, ep_num = 0, xtype = 0, interval = 0;
                        UInt16 mps = 0;
                        if ((*iface)->GetPipeProperties(iface, p, &dir, &ep_num, &xtype, &mps, &interval) == kIOReturnSuccess) {
                            UInt8 ep_addr = (uint8_t)(((dir == kUSBIn) ? 0x80 : 0x00) | (ep_num & 0x0f));
                            if (xtype == kUSBBulk && ep_addr == TARGET_EP_IN) *out_pipe_in = p;
                            if (xtype == kUSBBulk && ep_addr == TARGET_EP_OUT) *out_pipe_out = p;
                        }
                    }
                    if (*out_pipe_in && *out_pipe_out) {
                        *out_iface = iface;
                        (*plug)->Release(plug);
                        IOObjectRelease(isvc);
                        IOObjectRelease(iter);
                        return kIOReturnSuccess;
                    }
                    (*iface)->USBInterfaceClose(iface);
                }
                (*iface)->Release(iface);
            }
            (*plug)->Release(plug);
        }
        IOObjectRelease(isvc);
    }
    IOObjectRelease(iter);
    return kIOReturnNotFound;
}

static int bot_xfer(IOUSBInterfaceInterface300 **iface, UInt8 pipe_in, UInt8 pipe_out,
                    uint32_t *tag_io, bool dir_in, const uint8_t *cdb, uint8_t cdb_len,
                    uint8_t *buf, uint32_t xfer_len, UInt32 timeout_ms) {
    uint32_t tag = ++(*tag_io);
    uint8_t cbw[31];
    memset(cbw, 0, sizeof(cbw));
    write_le32(cbw + 0, 0x43425355u);
    write_le32(cbw + 4, tag);
    write_le32(cbw + 8, xfer_len);
    cbw[12] = dir_in ? 0x80 : 0x00;
    cbw[13] = 0;
    cbw[14] = cdb_len;
    memcpy(cbw + 15, cdb, cdb_len);

    IOReturn kr = (*iface)->WritePipeTO(iface, pipe_out, cbw, sizeof(cbw), timeout_ms, timeout_ms);
    if (kr != kIOReturnSuccess) {
        fprintf(stderr, "WritePipeTO(CBW) failed: 0x%x\n", kr);
        return -1;
    }

    if (xfer_len > 0) {
        if (dir_in) {
            UInt32 got = xfer_len;
            kr = (*iface)->ReadPipeTO(iface, pipe_in, buf, &got, timeout_ms, timeout_ms);
            if (kr != kIOReturnSuccess || got != xfer_len) {
                fprintf(stderr, "ReadPipeTO(IN) failed: 0x%x (got=%u exp=%u)\n", kr, (unsigned)got, xfer_len);
                return -1;
            }
        } else {
            kr = (*iface)->WritePipeTO(iface, pipe_out, buf, xfer_len, timeout_ms, timeout_ms);
            if (kr != kIOReturnSuccess) {
                fprintf(stderr, "WritePipeTO(OUT) failed: 0x%x\n", kr);
                return -1;
            }
        }
    }

    uint8_t csw[13];
    UInt32 csw_len = sizeof(csw);
    kr = (*iface)->ReadPipeTO(iface, pipe_in, csw, &csw_len, timeout_ms, timeout_ms);
    if (kr != kIOReturnSuccess || csw_len != 13) {
        fprintf(stderr, "ReadPipeTO(CSW) failed: 0x%x (len=%u)\n", kr, (unsigned)csw_len);
        return -1;
    }
    if (read_le32(csw) != 0x53425355u || read_le32(csw + 4) != tag || csw[12] != 0 || read_le32(csw + 8) != 0) {
        fprintf(stderr, "CSW error: status=%u residue=%u\n", csw[12], read_le32(csw + 8));
        return -1;
    }
    return 0;
}

static uint8_t *read_bin_file(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return NULL; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    rewind(f);
    if (sz <= 0 || sz > 262144) { fclose(f); return NULL; }
    uint8_t *buf = malloc((size_t)sz);
    if (!buf || fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        fclose(f); free(buf); return NULL;
    }
    fclose(f);
    *out_len = (size_t)sz;
    return buf;
}

static int verify_camera_identity(IOUSBInterfaceInterface300 **iface, UInt8 pipe_in, UInt8 pipe_out, uint32_t *tag) {
    uint8_t inq[36];
    if (bot_xfer(iface, pipe_in, pipe_out, tag, true, CDB_INQUIRY, sizeof(CDB_INQUIRY), inq, sizeof(inq), USB_TIMEOUT_MS) != 0) {
        return -1;
    }
    printf("SCSI INQUIRY: vendor='%.8s' product='%.16s' rev='%.4s'\n", inq + 8, inq + 16, inq + 32);
    if (memcmp(inq + 8, "Buildwin", 8) != 0 ||
        memcmp(inq + 16, "Media-Player", 12) != 0 ||
        memcmp(inq + 32, "1.00", 4) != 0) {
        fprintf(stderr, "SCSI identity guard mismatch.\n");
        return -1;
    }

    uint8_t cdb[16], tbl[512];
    make_cd_cdb(0x118u, 0x100u, 0xffffffffu, 0xffffffu, cdb);
    if (bot_xfer(iface, pipe_in, pipe_out, tag, true, cdb, 16, tbl, sizeof(tbl), USB_TIMEOUT_MS) != 0) {
        return -1;
    }
    char hash[65];
    sha256_hex(tbl, sizeof(tbl), hash);
    printf("SDK table SHA256=%s\n", hash);
    if (strcmp(hash, EXPECTED_SDK_SHA256) != 0) {
        fprintf(stderr, "Firmware fingerprint mismatch! Expected %s\n", EXPECTED_SDK_SHA256);
        return -1;
    }
    return 0;
}

static int upload_and_verify(IOUSBInterfaceInterface300 **iface, UInt8 pipe_in, UInt8 pipe_out, uint32_t *tag,
                             uint32_t load_addr, const uint8_t *payload, size_t len) {
    if (load_addr < SAFE_RAM_START || len == 0 || load_addr + len > SAFE_RAM_END) {
        fprintf(stderr, "Upload address 0x%08x (%zu B) outside safe RAM window 0x%08x..0x%08x\n",
                load_addr, len, SAFE_RAM_START, SAFE_RAM_END);
        return -1;
    }
    uint8_t cdb[16];
    for (size_t off = 0; off < len; off += 512) {
        uint32_t chunk = (len - off > 512) ? 512u : (uint32_t)(len - off);
        make_cd_cdb(0x110u, load_addr + (uint32_t)off, CACHE_WB_ADDR, 0u, cdb);
        if (bot_xfer(iface, pipe_in, pipe_out, tag, false, cdb, 16, (uint8_t *)(payload + off), chunk, USB_TIMEOUT_MS) != 0) {
            return -1;
        }
    }

    uint8_t *rb = malloc(len);
    if (!rb) return -1;
    for (size_t off = 0; off < len; off += 512) {
        uint32_t chunk = (len - off > 512) ? 512u : (uint32_t)(len - off);
        make_cd_cdb(0x118u, load_addr + (uint32_t)off, 0xffffffffu, 0u, cdb);
        if (bot_xfer(iface, pipe_in, pipe_out, tag, true, cdb, 16, rb + off, chunk, USB_TIMEOUT_MS) != 0) {
            free(rb);
            return -1;
        }
    }
    int cmp = memcmp(rb, payload, len);
    free(rb);
    if (cmp != 0) {
        fprintf(stderr, "Readback verification mismatch after RAM upload!\n");
        return -1;
    }

    /* Flush entire I-cache before executing newly uploaded RAM code */
    uint8_t dummy[4];
    make_cd_cdb(0x118u, SCRATCH_XFER_ADDR, ICACHE_INV_ADDR, 0u, cdb);
    if (bot_xfer(iface, pipe_in, pipe_out, tag, true, cdb, 16, dummy, 4, USB_TIMEOUT_MS) != 0) {
        return -1;
    }
    return 0;
}

static void chown_to_sudo_user(const char *path) {
    const char *suid = getenv("SUDO_UID");
    const char *sgid = getenv("SUDO_GID");
    if (suid && sgid && geteuid() == 0) {
        chown(path, (uid_t)strtoul(suid, NULL, 10), (gid_t)strtoul(sgid, NULL, 10));
    }
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage:\n"
                        "  %s check\n"
                        "  sudo %s backup-spi <spi_reader.bin> <out.bin>\n"
                        "  sudo %s exec-ram <payload.bin> <hex_addr> [hex_param]\n",
                argv[0], argv[0], argv[0]);
        return 2;
    }

    const char *cmd = argv[1];
    IOUSBDeviceInterface320 **dev = NULL;
    if (find_single_camera_device(&dev) != kIOReturnSuccess) return 1;
    printf("Matched USB device %04x:%04x with exact Variant-A config descriptor.\n", TARGET_VID, TARGET_PID);

    if (strcmp(cmd, "check") == 0) {
        printf("USB check OK (euid=%u).\n", (unsigned)geteuid());
        (*dev)->Release(dev);
        return 0;
    }

    if (geteuid() != 0) {
        fprintf(stderr, "Root privileges (sudo) required to detach IOUSBMassStorageDriver.\n");
        (*dev)->Release(dev);
        return 1;
    }

    printf("Unmounting camera volumes if mounted...\n");
    (void)system("/usr/sbin/diskutil unmount '/Volumes/TOYCAM' >/dev/null 2>&1");
    (void)system("/usr/sbin/diskutil unmount '/Volumes/NO NAME' >/dev/null 2>&1");
    usleep(300000);

    printf("Capturing USB device...\n");
    IOReturn kr = (*dev)->USBDeviceReEnumerate(dev, kUSBReEnumerateCaptureDeviceMask);
    (*dev)->Release(dev);
    dev = NULL;
    if (kr != kIOReturnSuccess) {
        fprintf(stderr, "USBDeviceReEnumerate(capture) failed: 0x%x\n", kr);
        return 1;
    }
    usleep(500000);

    bool opened = false;
    for (int attempt = 0; attempt < 15; attempt++) {
        if (find_single_camera_device(&dev) == kIOReturnSuccess) {
            kr = (*dev)->USBDeviceOpenSeize(dev);
            if (kr != kIOReturnSuccess) kr = (*dev)->USBDeviceOpen(dev);
            if (kr == kIOReturnSuccess) { opened = true; break; }
            (*dev)->Release(dev);
            dev = NULL;
        }
        usleep(300000);
    }
    if (!opened || !dev) {
        fprintf(stderr, "Failed to re-open captured camera.\n");
        return 1;
    }

    IOUSBInterfaceInterface300 **iface = NULL;
    UInt8 pipe_in = 0, pipe_out = 0;
    int exit_code = 1;
    if (open_interface_4(dev, &iface, &pipe_in, &pipe_out) != kIOReturnSuccess) {
        goto cleanup;
    }

    uint32_t tag = 0;
    if (verify_camera_identity(iface, pipe_in, pipe_out, &tag) != 0) goto cleanup;

    if (strcmp(cmd, "backup-spi") == 0) {
        if (argc < 4) {
            fprintf(stderr, "Usage: %s backup-spi <spi_reader.bin> <out.bin>\n", argv[0]);
            goto cleanup;
        }
        size_t stub_len = 0;
        uint8_t *stub = read_bin_file(argv[2], &stub_len);
        if (!stub || stub_len > 2048) { free(stub); goto cleanup; }
        if (upload_and_verify(iface, pipe_in, pipe_out, &tag, SPI_READ_LOAD, stub, stub_len) != 0) {
            free(stub); goto cleanup;
        }
        free(stub);

        uint8_t cdb[16], info[16];
        make_cd_cdb(0x118u, SCRATCH_XFER_ADDR, SPI_READ_LOAD, 0x00ffffffu, cdb);
        if (bot_xfer(iface, pipe_in, pipe_out, &tag, true, cdb, 16, info, sizeof(info), USB_TIMEOUT_MS) != 0) {
            goto cleanup;
        }
        uint32_t magic = read_le32(info);
        uint32_t jedec = read_le32(info + 4);
        uint32_t flash_size = read_le32(info + 8);
        printf("SPI JEDEC ID=0x%06x detected_size=%u bytes (%u KiB)\n", jedec, flash_size, flash_size / 1024u);
        if (magic != 0x53504944u || flash_size < 0x80000u || flash_size > 0x1000000u) {
            fprintf(stderr, "Unexpected SPI info response.\n");
            goto cleanup;
        }

        uint8_t *pass1 = malloc(flash_size);
        uint8_t *pass2 = malloc(flash_size);
        if (!pass1 || !pass2) { free(pass1); free(pass2); goto cleanup; }

        for (int pass = 0; pass < 2; pass++) {
            uint8_t *dst = (pass == 0) ? pass1 : pass2;
            printf("Reading SPI Flash pass %d/2 (%u bytes)...\n", pass + 1, flash_size);
            for (uint32_t off = 0; off < flash_size; off += 512u) {
                uint32_t chunk = (flash_size - off < 512u) ? (flash_size - off) : 512u;
                make_cd_cdb(0x118u, SCRATCH_XFER_ADDR, SPI_READ_LOAD, off, cdb);
                if (bot_xfer(iface, pipe_in, pipe_out, &tag, true, cdb, 16, dst + off, chunk, USB_TIMEOUT_MS) != 0) {
                    free(pass1); free(pass2); goto cleanup;
                }
                if ((off & 0x1ffffu) == 0u && off > 0u) {
                    printf("  pass %d: %u / %u KiB\n", pass + 1, off / 1024u, flash_size / 1024u);
                    fflush(stdout);
                }
            }
        }

        char h1[65], h2[65];
        sha256_hex(pass1, flash_size, h1);
        sha256_hex(pass2, flash_size, h2);
        printf("Pass 1 SHA256=%s\nPass 2 SHA256=%s\n", h1, h2);
        if (memcmp(pass1, pass2, flash_size) != 0) {
            fprintf(stderr, "ERROR: Pass 1 and Pass 2 mismatch!\n");
            free(pass1); free(pass2); goto cleanup;
        }

        FILE *outf = fopen(argv[3], "wb");
        if (!outf || fwrite(pass1, 1, flash_size, outf) != flash_size) {
            if (outf) fclose(outf);
            free(pass1); free(pass2); goto cleanup;
        }
        fclose(outf);
        chown_to_sudo_user(argv[3]);
        printf("Saved verified SPI Flash backup -> %s (head=%.4s)\n", argv[3], pass1 + 4);
        free(pass1); free(pass2);
        exit_code = 0;
    } else if (strcmp(cmd, "exec-ram") == 0) {
        if (argc < 4) {
            fprintf(stderr, "Usage: %s exec-ram <payload.bin> <hex_addr> [hex_param]\n", argv[0]);
            goto cleanup;
        }
        uint32_t load_addr = (uint32_t)strtoul(argv[3], NULL, 16);
        uint32_t param24 = (argc >= 5) ? ((uint32_t)strtoul(argv[4], NULL, 16) & 0x00ffffffu) : 0u;
        size_t plen = 0;
        uint8_t *payload = read_bin_file(argv[2], &plen);
        if (!payload) goto cleanup;

        printf("Uploading %zu B -> 0x%08x and executing (param=0x%x)...\n", plen, load_addr, param24);
        if (upload_and_verify(iface, pipe_in, pipe_out, &tag, load_addr, payload, plen) != 0) {
            free(payload); goto cleanup;
        }
        free(payload);

        uint8_t cdb[16], telem[64];
        make_cd_cdb(0x118u, SCRATCH_XFER_ADDR, load_addr, param24, cdb);
        if (bot_xfer(iface, pipe_in, pipe_out, &tag, true, cdb, 16, telem, sizeof(telem), USB_TIMEOUT_EXEC_MS) != 0) {
            goto cleanup;
        }

        uint32_t w[16];
        for (int i = 0; i < 16; i++) w[i] = read_le32(telem + i * 4);
        printf("Telemetry magic=0x%08x mode=%u\n", w[0], w[1]);
        if (w[0] == 0x50524F42u && w[1] == 0u) {
            printf("  osd_fb=0x%08x dac_rc=%d isr_count=%u chunks=%u lcd_frames=%u\n",
                   w[2], (int32_t)w[3], w[4], w[5], w[6]);
            printf("  flags: f1=%u f2=%u f4=%u last=%u peak_abs=%u\n",
                   w[7] & 0xffu, (w[7] >> 8) & 0xffu, (w[7] >> 16) & 0xffu, (w[7] >> 24) & 0xffu, w[8]);
            printf("  spr886c=0x%08x spr8870=0x%08x spr8874=0x%08x spr9140=0x%08x\n",
                   w[9], w[10], w[11], w[12]);
            printf("  lcd_fd=%d led_fd=%d adc=%u\n",
                   (int32_t)w[13], (int32_t)w[14], w[15]);
        } else if (w[0] == 0x50524F42u && w[1] == 1u) {
            printf("  captured %u button events (idle_adc=%u):\n", w[2], w[3]);
            for (uint32_t i = 0; i < w[2] && i < 6u; i++) {
                printf("    [%u] key_id=0x%02x  adc=%u (0x%03x)\n", i, w[4 + i * 2], w[4 + i * 2 + 1], w[4 + i * 2 + 1]);
            }
        }
        exit_code = 0;
    } else {
        fprintf(stderr, "Unknown command: %s\n", cmd);
    }

cleanup:
    if (iface) {
        (*iface)->USBInterfaceClose(iface);
        (*iface)->Release(iface);
    }
    if (dev) {
        (*dev)->USBDeviceClose(dev);
        IOReturn rkr = (*dev)->USBDeviceReEnumerate(dev, kUSBReEnumerateReleaseDeviceMask);
        if (rkr != kIOReturnSuccess) {
            printf("Note: USB release returned 0x%x; replug USB cable if storage does not remount.\n", rkr);
        }
        (*dev)->Release(dev);
    }
    return exit_code;
}
