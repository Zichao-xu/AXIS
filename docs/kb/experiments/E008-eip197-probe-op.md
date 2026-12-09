# E008 op 上 EIP-197 专用加密引擎：现状只读探查

- 日期：2026-12-10
- 方式：只读（/proc/crypto、lsmod、/proc/interrupts、dmesg、/lib/firmware、可用工具），不装包、不加载模块。

## 观察

1. 【实测】驱动 `crypto_safexcel` 已加载，固件 `/lib/firmware/inside-secure/eip197_minifw/{ifpp,ipue}.bin` 在位；dmesg：`EIP197:331(7,1,8,4)-HIA:272(2,5,5),PE:151/450`。
2. 【实测】它向内核加密 API 注册了 `gcm(aes)`、`rfc4106(gcm(aes))`（IPsec ESP 用）、`rfc4543`、`ctr/cbc/ecb(aes)` 与多种 authenc 组合，**优先级 300**——与 ARM CE 软件实现（`gcm-aes-ce`、`rfc4106-gcm-aes-ce`）**相同**。同优先级时由注册顺序决定谁被选中，需实测确认。
3. 【实测】引擎的 4 个中断计数全为 0：开机 15 小时，**从未被使用**。
4. 【实测】用户态没有通道：内核无 AF_ALG（`algif_aead` 等符号与模块都不存在），无 `/dev/crypto`；也没有 ESP/xfrm 模块与 ip-full。也就是说，**用户态的 AXIS 进程在 op 上用不到 EIP-197**。
5. 【他人结论，论坛 S-R4-01】BPI-R4 上联发科的 crypto-eip **inline 模式**设置 IPsec 时内核崩溃；联发科称其 look-aside 模式不稳定、已禁用。另有用户称把 safexcel 编成模块后可得到 `/dev/crypto`。

## 解读（推断）

- EIP-197 只能从**内核**里用（或经 AF_ALG / cryptodev 从用户态绕一次系统调用）。对 AXIS：
  - 用户态核心 + AF_ALG：每次请求一次系统调用，在 E007 F1 已看到"每包固定开销"是 op 小包的主矛盾，AF_ALG 只会更糟；只可能对大批量大包有意义。
  - 内核态数据面（WireGuard 内核版那样）：可以直接异步提交给 safexcel；但 E002 已注明 safexcel 是异步接口，小包延迟与中断成本未知。
  - inline（网卡直通加解密）模式：联发科自己的实现不稳定，且绑定 IPsec 报文格式，不适用于自定义协议。
- 因此 EIP-197 是否值得，取决于一个内核侧实验：用内核加密 API 分别绑定 `safexcel-gcm-aes` 与 `gcm-aes-ce`，测不同包长、不同并发下的吞吐、CPU 占用与延迟。

## 下一步需要的条件（未做）

- 要么在 op 上装 ESP/xfrm 模块与 ip-full（改动现役路由器的软件包，与内核版本须匹配），要么加载一个自编的测试模块（记忆中有"强塞自编 kmod 会 Oops"的前科）。两者都超出"非破坏性"的范围，**需要 adams 决定**：在现役卡上做，还是换到备用卡上做。
