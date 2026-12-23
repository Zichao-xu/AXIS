# E055 · Format 7 Mesh conformance (draft)

`d017-format7-only` · tested at `e7bc098` · unchanged code at `5ea6131` · M1 and the documentation findings fixed on `main` in `8e6c45b`

**One confirmed defect.** The administrator could grant exits and subnets
after direct admission (6/6), but all 12 equivalent edits after delegated
admission failed. Single-use and expiry checks passed in the cases below.
Fixed in `8e6c45b`: an administrator edit now clears the delegation, and
`three.py --managed-offline` edits every role after redemption (not rerun
for this record).

[D017](../decisions/D017-one-way-to-form-a-network.md), the delegation design (Xtrim `docs/mesh-phase-two.md`)
and the client guide (Xtrim `mesh/native/MANAGED.md`) govern enrollment.
[E047](../../spec/axis-e047.md) §§1, 3 and 10 exclude it from the transport proof.
Source references without a directory are under `mesh/native/`.

## M1 · Administrator role changes fail after delegated admission

**Medium · confirmed.** A created the network and directly admitted B.
B admitted C while administrator A was offline.
After A returned, all three clients held identical rosters. A tried
`set-subnet` and `set-exit` on C, A and B in turn, synchronizing and clearing
each successful grant.

| Linux arm64, three isolated members | Grants applied | Result |
| --- | ---: | --- |
| Direct admission | 6/6 | All three copies synchronized |
| Delegated, before expiry | 0/6 | Last attempt 15.17 s into a 90 s lifetime |
| Delegated, after expiry | 0/6 | Membership and traffic survived the 20 s deadline |

Every failure returned status 1 and `invalid membership signature`.
All three rosters stayed unchanged. No unauthorized grant was observed.

**Cause.** The next administrator checkpoint should incorporate C
(`docs/mesh-phase-two.md:61–66`). Both edits retain `claimed = 1`
(`admission.h:136–166`). The administrator signs the complete new roster
(`main.c:92–115`), but the verifier still requires a plain final peer
and checks the signature against the reconstructed parent
(`grant.h:32–62`). Verification fails before publication.

**Failing regression.** This additional check reproduced the error on the
first grant in a disposable copy of `mesh/lab/managed.py:166`, before withdrawal
in `three.py --managed-offline`. The matrix above recorded each result separately.

```python
wait(lambda: len(members("a")) == 3 and
     len({(root / n / "network").read_bytes() for n in "abc"}) == 1)
for n in "cab":
    for op, value in [("set-subnet", "192.168.77.0/24"), ("set-exit", "192.0.2.1")]:
        run("a", op, ips[n], value, data="fixture\n")
        run("a", op, ips[n], "off", data="fixture\n")
```

## What each signature covers

The administrator signs the header and every active entry with ML-DSA-44
under `AXIS signed directory v7`. Both sides use `encoded` and `policy_size`
(`roster.h:1–51`, `main.c:113–115`, `grant.h:29–34`).
The **11,091 + 2,793 × count** signed bytes precede the 2,420-byte
`Bundle.sig`. Transport padding must be zero. The admission reply seals the full buffer.

### Roster

All 14 header fields and 12 fields per entry below are signed in an
administrator checkpoint. Delegation preserves that signature over the parent
and permits one appended member under the following checks.

| Record | Fields, in serialization order | Delegated verification |
| --- | --- | --- |
| Header | `magic`, `version`, `count`, `admin` | Same format and administrator. Reconstruct parent count and canonical revision by subtracting one from each. |
| Grant | `serial`, `delegate`, `until`, `bearer`, `ip`, `ct` | Retain the signed serial, admission ID of the delegate, deadline, invitation key, reserved IP and KEM ciphertext. The admission ID selects the delegate's signed verification key. |
| Delegation | `proof`, `device`, `receipt`, `claimed` | Zero these for parent verification. Require flag 1 and all three claim signatures for the append. |
| Card | `key`, `ip`, `admission` | Decode the canonical node ID for the claim. Match IP and admission ID to the grant IP and serial. |
| Card | `hints.v4`, `hints.v6`, `alternate`, `auth.pk`, `auth.kem` | Both hints and keys enter the claim. Alternate addresses must be zero. |
| MemberInfo | `name`, `endpoint`, `role`, `subnet` | Compare the whole record to the generated name, `-`, `peer`, `-`. Existing entries remain signed by the administrator. |

`subnet` occupies the final 19 bytes at offset 2,774 of every entry, including
the last. See `mesh.h:43–75`, `offline.h:11–31,70–101` and `grant.h:3–63`.

### Applications and claims

| Signer and context | Signed input | Sign and verify |
| --- | --- | --- |
| Joining device · `AXIS application v6` | Direct application prefix, 2,548 bytes. `id`, `auth.pk`, `auth.kem`, `hints.v4`, `hints.v6` | `admission.h:10–19,313–315,371–385` |
| Administrator · `AXIS admission relay v6` | Relay registration prefix, 104 bytes. `challenge`, `route`, `until`, `helper` | `invite_relay.h:5–14,40–47,114–129` |
| Invitation key · `AXIS bearer v7` | Full claim → `Request.proof` → `Delegation.proof` | `admission.h:375–381`, `offline.h:74–77`, `grant.h:19–23` |
| Joining device · `AXIS claim v7` | Full claim → `Application.sig` → `Delegation.device` | `admission.h:375–381`, `offline.h:74–77`, `grant.h:19–23` |
| Designated member · `AXIS redemption v7` | Full claim → `Delegation.receipt` | `offline.h:93–101`, `grant.h:56–62` |

All three delegated signatures cover the same 2,612 bytes in order.
`network` is the administrator fingerprint, followed by `serial`, `id`,
`auth.pk`, `auth.kem`, `hints.v4` and `hints.v6` (`offline.h:1–7`).
The recipient also checks the administrator pin, grant serial, local identity
and keys before saving (`admission.h:489–506`).

### Ticket, transport and address fields

The private ticket is a bearer credential without a whole-ticket signature.
Membership derives from the verified roster and any delegated certificate.

| Fields | Protection and purpose |
| --- | --- |
| `Ticket.magic`, `until`, `admin`, `secret` | Variant and expiry checks, pinned administrator digest and bootstrap key. A delegate takes its deadline and encapsulated secret from the signed grant (`admission.h:182–195,351–368`, `offline.h:58–68`). |
| `hints.v4/v6`, `via.v4/v6`, `mapped`, private `serial`, `seed` | Hints guide dialing. The serial enters the claim. The seed derives the bearer key. The ready MAC binds serial, both hints and mapped tuple (`offline.h:8–10,40–50`, `admission.h:375–385`). |
| `Request.salt`, `data`, `mac`, optional `proof` | Salt enters key derivation. AEAD binds the request to the administrator pin and the reply to the request tag. The separate proof signs the claim (`admission.h:44–76`). |
| UDP `kind`, `index`, `salt`, `cookie`, `data` | Ticket HMAC covers all transmitted fields after `mac`. The cookie binds source tuple and salt (`invite_udp.h:7–11,24–51,75–95`). |
| Sync `magic`, `kind`, `rev`, `block`, `data` | Pair HMAC covers the transmitted bytes after `mac`. Reassembly still requires directory verification (`sync.h:70–77,177–201,224–235`). |
| MQTT `type`, `length`, `hi`, `lo`, `topic` | After CONNACK and SUBACK the receiver checks framing and the subscribed topic. The topic also supplies AEAD associated data. |
| `HintBox.salt`, `body`, `tag` | Salt enters directional key derivation. AEAD covers `mapped`, `v6` and `stamp`. Ticket mode checks expiry. Pair mode checks zero stamp and a challenge echo in `v6` (`transport.h:128`, `signal_path.h:5–12,35–57,92–101,113–155`). |

## Single use and expiry

- **Direct.** `join` runs `accept`. D017 removed standalone Mesh `enroll`
  (`interop.py:38–39`). The issuer closes competing listeners,
  checks expiry, commits once and returns. UDP retries reuse the same response
  (`app/main.c:393–411`, `admission.h:310–340`, `invite_udp.h:97–123`).
- **Reservation.** A pending grant blocks further issuance and role edits.
  The designated volunteer records a permit on a verified live update.
  The issuer verifies the ready MAC and serial before printing the ticket
  (`admission.h:147,171–195`, `main.c:151–172`, `redemption.h:26–39`, `offline.h:33–53`).
- **Redemption.** The worker checks the permit, identity, both applicant
  signatures and `now < until`. It creates the spent record exclusively,
  syncs it, removes the permit, syncs the directory on POSIX, then signs
  (`redemption.h:8–10`, `offline.h:58–101`, `keys.c:51–54`). It checks time
  again before requesting commit (`admission.h:325–329`). Equality is expired.
  Delivery may finish later. Admission survives expiry.
- **Assumptions.** One administrator writer and intact redeemer state.
  Lost delivery can leave a spent ticket (`docs/mesh-phase-two.md:34–46,61–67`).

## Route authorization

Updates require the same administrator, valid signatures and a newer revision.
An exit requires a signed role, valid endpoint and local selection of another
member. Desktop default routes wait for pairing and DNS. A signed RFC 1918
subnet must be aligned and disjoint from member addresses and other signed
subnets. It joins that peer's allowed prefixes. A local overlap suppresses the
OS route (`main.c:151–179,206–229,245–249`, `mesh.h:76–94`, `roster.h:64–90`,
`lan.c:245–269,280–324,440–480`).

OpenWrt gates WAN/DNS and LAN forwarding separately using the verified self row
(`main.c:343–351`, `packages/openwrt/gateway:28–32,69–100`). iOS selects a signed
exit by ID and routes hosts and an optional default. Signed subnet routing
remains open (`platform/ios/flow.c:71–79,196–205`, `platform/ios/AxisTunnel.m:34–42`).

## Verification

| Environment | Result |
| --- | --- |
| Linux arm64 VM · isolated namespaces, userspace | Stock `mesh/lab/three.py --managed-offline` passed redemption after restart, rejection of reuse after restart, traffic, reconciliation and revocation. `--exit` passed independent subnet and exit routing and withdrawal. Member traffic continued. DNS configuration used a recorder. |
| Additional CLI lifecycle | A second pending reservation was declined. An unused 20 s ticket expired without admission or a spent record. A fresh ticket left one spent record, no permit and a plain peer. Traffic continued 21 s later. |
| macOS arm64 | `make test`, `sh mesh/native/darwin.sh`, `python3 mesh/native/interop.py core/build/lib/axis-mesh/axis-mesh`, `make -C core -f ../mesh/lab/offline.mk offline` and `sh packages/scripts/test-exit-dns.sh` passed. The last two use lab records and a mock firewall respectively. |
| ProVerif · `mesh/lab/offline.pv:1–38` | 3/3 expected results. Admission requires approval and spending, a serial binds one key, and admission is reachable. The model assumes one signing decision and omits clocks and persistence. |
| Compile only · arm64 and x86-64 on macOS, Linux and Windows | 6/6 targets matched the macOS arm64 Clang layout across 15 records and 232 width, size and offset assertions each. |
| Earlier `c2566af` · unchanged Mesh sources | Expired direct ticket declined. 100/100 sequential UDP joins through 101 members yielded identical rosters. 98/98 recipients saw both grants, then member 101 saw withdrawal. Valid MQTT fixture exchanges passed 4/4 connections and 3/3 hints across ticket and pair modes. |

**Fuzzing.** libFuzzer with ASan and UBSan on macOS arm64, 30 minutes per
target, harness outside the repository. The MQTT address channel
(`channel_tick`, including publications sealed with the correct key so the
ticket and pair checks after decryption run) completed 31.4 M executions; the
STUN response parser (`stun_receive`) completed 819 M. Neither crashed, timed
out or reported a sanitizer error; coverage stopped growing at 131 and 34
edges. Not fuzzed: invitation and join, `pair_receive` and roster sync, which
all check a MAC or AEAD first; Linux and Windows builds.

**Outside this review.** No proof of parser safety, simultaneous
production redemption, crash recovery, clock changes or storage rollback.
No kernel path, physical routing, live OpenWrt firewall, iOS or Windows runtime
acceptance. The [handoff review](../../HANDOFF.md) remains open.

## Confirmed documentation findings

| Severity | Location and input | Observed consequence |
| --- | --- | --- |
| Low | `docs/mesh-phase-two.md:51–56` · grow a roster from 1 to 101 members | Files measured 16,304 and 295,604 bytes against 16,286 and 293,686 documented. The guide budgets 711,563 bytes for transfer. Compiled `Wire` is 295,604 bytes, the sealed admission response 295,620 before framing (`mesh/native/roster.h:3–10`, `mesh/native/admission.h:61–73`). |
| Low | `docs/mesh-phase-two.md:57–58` · choose a client for an existing network | The guide says formats 4–6 retain their encodings. D017 lines 7–8 retire them. The reader accepts only format 7 (`mesh/native/roster.h:33`). The guide gives conflicting migration advice. |
| Informational | `docs/kb/decisions/D017-one-way-to-form-a-network.md:10`, `mesh/native/lan.c:243`, `mesh/native/live.h:39` · follow the longest-match reference | All three point to §8. E047 defines prefix ownership in §7.6 (`docs/spec/axis-e047.md:166–168`). |

On `main` at `2404410` all three are corrected by `8e6c45b`: the guide gives
16,304 and 295,604 bytes and calls 711,563 bytes the fixed transport envelope
(not re-measured here), drops the format 4–6 note, and all three references
cite §7.6.
