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

## 下一步需要的条件（第一版记录，已被下文第二部分取代）

- 要么在 op 上装 ESP/xfrm 模块与 ip-full（改动现役路由器的软件包，与内核版本须匹配），要么加载一个自编的测试模块（记忆中有"强塞自编 kmod 会 Oops"的前科）。两者都超出"非破坏性"的范围，**需要 adams 决定**：在现役卡上做，还是换到备用卡上做。

---

# 第二部分（2026-12-10 下午）：内核侧实测

adams 同意在现役卡上做，前提是不影响正常使用。

## 做法

1. 唤醒 7945HX（A-1，op 上 etherwake），在编出 op 现役内核的那份树（WSL `~/w/owb`）里做模块。先核对：树中打包后的 veth / wireguard / authenc / crypto_safexcel 四个模块与 op 上 /lib/modules/7.3.1 的 **md5 逐一相同**，`UTS_VERSION` 相同，确认就是现役内核的树。模块在独立目录外部构建（`M=`），不改树的 .config。脚本：`lab/kmod/`。
2. **AF_ALG（用户态）**：编出 af_alg.ko + algif_aead.ko，版本标记一致、无未解析符号，加载成功。但 7.x 内核新增了 AF_ALG 白名单：`af_alg_restrict` 默认 1，aead 只允许 `ccm(aes)`（给 bluez），其他名字一律返回 ENOENT（`crypto/af_alg.c` `af_alg_check_restriction`）。放开要把这个安全限制调成 0，**按安全规则没有做**；两个模块已卸载。
   - 【事实】这意味着在 7.x 内核上，**用户态程序经 AF_ALG 使用 AES-GCM 硬件引擎默认就被关掉了**；对 AXIS 来说用户态这条路在新内核上不成立。
3. **tcrypt（内核态）**：把内核自带的 `crypto/tcrypt.c` 复制为 axis_tcrypt，只加一个 `drv=` 参数和两种模式（9211 一次一个请求；9215 多个请求并发），AES-256-GCM。

## 结果

ARM CE（`gcm-aes-ce`，内核里，一次一个请求）：

| 载荷 | 加密 次/秒 | 吞吐 | 每次 |
|---|---|---|---|
| 16 B | 1,765,749 | — | 566 ns |
| 64 B | 1,824,875 | 0.93 Gb/s | 548 ns |
| 512 B | 888,745 | 3.6 Gb/s | 1.13 µs |
| 1420 B | 420,904 | 4.8 Gb/s | 2.38 µs |
| 8192 B | 89,663 | 5.9 Gb/s | 11.2 µs |

解密与加密相差 1% 以内。期间 EIP 中断 0 次。

**EIP-197（`safexcel-gcm-aes`）：第一个请求就没有完成。** insmod 进程进入不可中断等待（D 状态），引擎 4 个中断计数始终为 0，dmesg 无任何错误。

## 解读

1. 【实测】这台 op 的 7.3.1 主线内核上，EIP-197 **提交后不产生完成中断**。设备树中断号（SPI 214–217 = 硬件中断 246–249）与 /proc/interrupts 一致，排除了中断号写错。
2. 【事实】内核配置 `CONFIG_CRYPTO_SELFTESTS` 未开启，所以 /proc/crypto 里的 `selftest: passed` 只表示"没测"，**这块引擎在这个内核上从未被验证过可用**。可能原因（【推断】，未查证）：主线 dtsi 里没有时钟 / 电源域属性，引擎时钟未开；或 eip197 minifw 与引擎版本不匹配；或联发科 SDK 有主线缺失的初始化。
3. 【实测】内核里调用 ARM CE 的 AES-GCM，64 字节每次 548 ns，与用户态 OpenSSL EVP（697 ns）同一量级；用户态直接调用的最小实现是 578 ns（E007）。内核态本身不能消掉每包固定开销。
4. 【推断】对 AXIS：EIP-197 目前不是可用选项（用户态被 7.x 的 AF_ALG 限制挡住，内核态在这台机器上不工作）。重开条件：先让引擎在 op 内核上真正工作（打开自测，查时钟 / 固件），再谈性能。

## 处置

- adams 决定（[D002](../decisions/D002-no-soc-crypto-engine-dependency.md)）：记为**当前平台限制**，不另立研究线；核心不依赖任何 SoC 专用加密引擎，专用硬件以后走独立加速模块。

## 遗留状态（重要）

- op 上留着一个卡在 D 状态的 insmod（axis_tcrypt，状态 `coming`）。它无法被终止，也无法卸载，**直到下次重启自动消失**。影响：平均负载显示多 1，不占 CPU，路由与上网正常（测后 ping 223.5.5.5 正常）。
- **风险提示**：safexcel 与 ARM CE 的 `gcm(aes)` 优先级都是 300。今后若在 op 上启用 IPsec / MACsec 等内核 AES-GCM 用户，可能选中 safexcel 而同样卡死。在引擎修好之前，这类功能应先确认实际选中的驱动，或不加载 crypto_safexcel。
