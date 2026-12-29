/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
// Offline two-party provisioning. The two public cards are exchanged over
// an authenticated channel. No private key or pair secret travels in argv.
#pragma once
#include "axis/auth.h"
#include "axis/aead.h"
#include <fcntl.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

typedef struct {
    uint8_t node[32], dsa[AXIS_DSA_PK], kem[AXIS_MLKEM_PK_LEN];
} pq_public;
typedef struct {
    uint8_t node[32], dsa[AXIS_DSA_SK], kem[AXIS_MLKEM_SK_LEN];
    pq_public pub;
} pq_identity;
typedef struct {
    pq_public pub;
    uint8_t sig[AXIS_DSA_SIG];
} pq_card;
typedef struct {
    uint8_t ct[AXIS_MLKEM_CT_LEN], enc[32], tag[16];
} pq_box;
typedef struct {
    pq_public party[2];
    pq_box box[2];
} pq_body;
typedef struct {
    pq_body body;
    uint8_t sig[AXIS_DSA_SIG];
} pq_pair;
#define CARD_CTX "AXIS standalone card v2"
#define PAIR_CTX "AXIS standalone pair v2"
enum { PQ_LINE = 2 * sizeof(pq_pair) + 128 };

static void pq_hex(FILE *f, const void *data, size_t n) {
    const uint8_t *p = data;
    const char *digits = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        fputc(digits[p[i] >> 4], f);
        fputc(digits[p[i] & 15], f);
    }
    fputc('\n', f);
}
static int pq_decode(const char *s, void *out, size_t n) { return strlen(s) != 2 * n || parse_hex(s, out, n); }
static int pq_write(const char *path, const char *prefix, const void *obj, size_t n) {
#ifdef _WIN32
    int fd = _open(path, _O_CREAT | _O_EXCL | _O_BINARY | _O_WRONLY, _S_IREAD | _S_IWRITE);
#else
    int fd = open(path, O_CREAT | O_EXCL | O_WRONLY, 0600);
#endif
    if (fd < 0) {
        perror(path);
        return -1;
    }
    FILE *f = fdopen(fd, "wb");
    if (!f) {
        close(fd);
        remove(path);
        return -1;
    }
    fputs(prefix, f);
    pq_hex(f, obj, n);
    int bad = ferror(f);
    if (fclose(f) || bad) {
        remove(path);
        return -1;
    }
    return 0;
}
static int pq_read(const char *path, void *obj, size_t n, int identity) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        perror(path);
        return -1;
    }
    char line[PQ_LINE];
    int bad = 1;
    while (fgets(line, sizeof line, f)) {
        char *v = trim(line);
        if (identity && !strcasecmp(v, "[Interface]"))
            continue;
        if (identity && !strncasecmp(v, "PQIdentity", 10)) {
            v = trim(v + 10);
            if (*v != '=')
                break;
            v = trim(v + 1);
        } else if (identity && (!*v || *v == '#' || strchr(v, '=')))
            continue;
        bad = pq_decode(v, obj, n);
        if (!identity && fgetc(f) != EOF)
            bad = 1;
        break;
    }
    axis_wipe(line, sizeof line);
    fclose(f);
    return bad;
}
static int pq_check_card(const pq_card *c) { return axis_dsa_verify(c->sig, &c->pub, sizeof c->pub, CARD_CTX, c->pub.dsa); }
static int pq_create(const char *file, int profile, pq_identity *id) {
    pq_card c;
    if (axis_randombytes(id->node, 32) || axis_mlkem_keypair(id->pub.kem, id->kem) ||
        axis_dsa_keypair(id->pub.dsa, id->dsa))
        return -1;
    axis_node_id(id->pub.node, id->node);
    c.pub = id->pub;
    if (axis_dsa_sign(c.sig, &c.pub, sizeof c.pub, CARD_CTX, id->dsa) || pq_check_card(&c))
        return -1;
    char *path = malloc(strlen(file) + 5);
    if (!path)
        return -1;
    sprintf(path, "%s.pub", file);
    int err = pq_write(file, profile ? "[Interface]\nPQIdentity = " : "", id, sizeof *id);
    if (!err && pq_write(path, "", &c, sizeof c)) {
        remove(file);
        err = -1;
    }
    free(path);
    return err;
}
// A fresh KEM shared secret wraps exactly one 32-byte root at counter zero.
static int pq_wrap(pq_box *b, const pq_public *p, const uint8_t root[32]) {
    uint8_t key[32];
    axis_aead a;
    int err = axis_mlkem_encaps(b->ct, key, p->kem) || axis_aead_init(&a, key);
    axis_wipe(key, 32);
    if (err)
        return -1;
    axis_aead_seal(&a, 0, p->node, 32, b->enc, root, 32, b->tag);
    axis_aead_wipe(&a);
    return 0;
}
static int pq_issue(pq_pair *pair, const pq_identity *id, const pq_public *other) {
    pq_body *b = &pair->body;
    b->party[0] = id->pub;
    b->party[1] = *other;
    uint8_t root[32];
    int err = axis_randombytes(root, 32) || pq_wrap(b->box, &id->pub, root) || pq_wrap(b->box + 1, other, root);
    axis_wipe(root, 32);
    return err || axis_dsa_sign(pair->sig, b, sizeof *b, PAIR_CTX, id->dsa);
}
static int pq_open(const pq_identity *id, const pq_pair *pair, const uint8_t pin[32], uint8_t remote[32], uint8_t psk[32]) {
    const pq_body *b = &pair->body;
    int me = memcmp(&id->pub, b->party, sizeof id->pub) != 0;
    const pq_public *other = &b->party[1 - me];
    uint8_t digest[32], key[32], root[32], x[32];
    axis_sha3(digest, (const uint8_t *)other, sizeof *other);
    axis_node_id(x, id->node);
    if (axis_ct_compare(pin, digest, 32) || memcmp(&id->pub, b->party + me, sizeof id->pub) ||
        !memcmp(id->pub.node, other->node, 32) || !memcmp(id->pub.kem, other->kem, sizeof other->kem) ||
        !memcmp(id->pub.dsa, other->dsa, sizeof other->dsa) || memcmp(x, id->pub.node, 32) ||
        axis_dsa_verify(pair->sig, b, sizeof *b, PAIR_CTX, b->party[0].dsa))
        return -1;
    const pq_box *box = b->box + me;
    axis_aead a;
    int err = axis_mlkem_decaps(key, box->ct, id->kem) || axis_aead_init(&a, key);
    axis_wipe(key, 32);
    if (err)
        return -1;
    err = axis_aead_open(&a, 0, id->pub.node, 32, root, box->enc, 32, box->tag);
    axis_aead_wipe(&a);
    if (!err) {
        axis_sha3(digest, (const uint8_t *)pair, sizeof *pair);
        axis_kdf(psk, NULL, NULL, root, digest, 32);
        memcpy(remote, other->node, 32);
    }
    axis_wipe(root, 32);
    return err;
}
static int pq_command(int argc, char **argv) {
    const char *op = argv[1];
    pq_identity id;
    int create = !strcmp(op, "init") || !strcmp(op, "genkey"), issue = !strcmp(op, "pair");
    int err = create ? pq_create(argv[2], !strcmp(op, "init"), &id) : pq_read(argv[2], &id, sizeof id, 1);
    if (!err && argc == 3) {
        uint8_t node[32];
        axis_node_id(node, id.node);
        err = memcmp(node, id.pub.node, sizeof node);
        if (!err) pq_hex(stdout, node, sizeof node);
    }
    if (!err && argc == 5) {
        pq_card card;
        pq_pair pair;
        uint8_t pin[32], peer[32], psk[32];
        err = pq_read(argv[3], &card, sizeof card, 0) || pq_check_card(&card);
        if (!err) {
            axis_sha3(pin, (uint8_t *)&card.pub, sizeof card.pub);
            err = (issue ? pq_issue(&pair, &id, &card.pub) : pq_read(argv[4], &pair, sizeof pair, 0)) ||
                  pq_open(&id, &pair, pin, peer, psk);
            axis_wipe(psk, 32);
        }
        if (!err && issue)
            err = pq_write(argv[4], "", &pair, sizeof pair);
        if (!err && !issue) {
            pq_hex(stdout, peer, 32);
            pq_hex(stdout, pin, 32);
            pq_hex(stdout, &pair, sizeof pair);
        }
    }
    axis_wipe(&id, sizeof id);
    if (err)
        fprintf(stderr, "AXIS: check the PQ identity, authenticated peer card and pairing file.\n");
    return err ? 2 : 0;
}
static int pq_dispatch(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "fingerprint")) {
        pq_card card;
        uint8_t pin[32];
        if (pq_read(argv[2], &card, sizeof card, 0) || pq_check_card(&card)) {
            fprintf(stderr, "AXIS: invalid signed public card.\n");
            return 2;
        }
        axis_sha3(pin, (uint8_t *)&card.pub, sizeof card.pub);
        pq_hex(stdout, pin, 32);
        return 0;
    }
    if ((argc == 3 && (!strcmp(argv[1], "init") || !strcmp(argv[1], "genkey") || !strcmp(argv[1], "pubkey"))) ||
        (argc == 5 && (!strcmp(argv[1], "pair") || !strcmp(argv[1], "pq-import"))))
        return pq_command(argc, argv);
    return -1;
}
