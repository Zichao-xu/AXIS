# SN02 Tailscale：magicsock、DISCO 与后量子握手

> 读的版本：tailscale/tailscale e611b3c（2026-12-09）；tailscale/wireguard-go fa9c992（2026-12-05，Tailscale 维护的分叉）。

## 1. 规模

`wgengine/magicsock/`（不含测试）约 2 万行：`magicsock.go` 4930、`endpoint.go` 2378、`relaymanager.go` 1150、`derp.go` 1088 …；`disco/disco.go` 658。

- 【推断】Tailscale 在 WireGuard 之下补的"连接能力"，代码量约为 WireGuard 协议核心的 7–10 倍。

## 2. 两套身份、两套状态机

- 【事实 `disco/disco.go`】DISCO 消息头：6 字节魔数 + **发送方 disco 公钥（32 字节）** + 24 字节随机数，之后是 NaCl box 加密的载荷（类型 + 版本 + 内容）。类型：Ping、Pong、CallMeMaybe、BindUDPRelayEndpoint（及 Challenge/Answer）、CallMeMaybeVia、AllocateUDPRelayEndpoint 请求/响应。
- 【事实】disco 密钥与 WireGuard 节点密钥是**两对不同的密钥**；DISCO 用 NaCl box，WireGuard 用 Noise。
- 【事实 `magicsock.go` 常量】`heartbeatInterval` 3 秒；`trustUDPAddrDuration` 6.5 秒；`upgradeUDPDirectInterval` 1 分钟；`sessionActiveTimeout` 45 秒；`goodEnoughLatency` 5 毫秒。
- 【事实 `endpoint.go: addrForSendLocked`】最佳 UDP 地址在信任期内直接用；不在信任期内（或强制镜像）则**同时**经 DERP 和 UDP 发送。
- 【事实 `endpoint.go: betterAddr`】路径比较：同地址比 MTU；经 Geneve 封装的中继路径降级；按延迟相对差打分（0–100），再给回环 +50、链路本地 +30、私有地址 +20，IPv6 加分。
- 【推断】这是一套**完整的路径层**：候选、探测、信任期、心跳、评分、镜像发送，全部在 WireGuard 不可见的地方运行。WireGuard 自己的定时器（重新握手、保活）与它互不知情。

## 3. 两层耦合的证据：握手"重试位"

- 【事实 tailscale/wireguard-go `noise-protocol.go`】把消息类型字段（32 位）的最高位定义为"重试"标记：`PacketIsRetry` 让 Bind 层判断这是不是重试的握手包，以便走更可靠但更贵的路径；注释明确说明这只是提示、不具密码学保证。
- 【推断】路径层需要知道会话层的状态（"握手在重试"）才能做出好的选路决策。分层架构下只能靠在报文上打补丁来传递这一信息。**这是"路径管理放在加密会话之下"的结构性代价的直接证据**。

## 4. 后量子握手（v1.106）

- 【事实 changelog v1.106.3（2026-12-02）】v1.106 及以上节点之间，WireGuard 握手包含 ML-KEM-768；`tailscale status` 显示 `hybrid-pq`，协议标识 `wg-v1-ts-pqh-v1`（v1.106.4）。
- 【事实 分叉源码】Noise 构造名 `Noise_IKhfs+psk2_25519+MLKEM768_ChaChaPoly_BLAKE2s`；使用 Go 标准库 `crypto/mlkem`。
- 【事实】发起报文从 148 字节变为 148 + 1184 + 16 = **1348 字节**；响应从 92 变为 92 + 1088 + 16 = **1196 字节**。
- 【事实】**类型字段不变，靠报文长度区分经典版与混合版**（解析时 `len(b)` 等于哪个常量就按哪个解析）。
- 【事实】`hfs`（hybrid forward secrecy）只在**临时密钥**上加 ML-KEM：抵御"现在截获、将来解密"；**身份认证仍只依赖 X25519 静态密钥**。
- 【推断】这是"在不能加版本号的协议上做迁移"的典型做法：用长度当版本，用保留位当信令。可行，但每做一次就消耗一点协议的"余量"。1348 字节的发起报文加 IPv6/UDP 头为 1396 字节，**超过 IPv6 最小 MTU 1280**，在隧道套隧道等低 MTU 路径上可能被分片或丢弃（未实测，登记为 H-CR-06）。

## 5. 对 AXIS 的启示（推断）

- 路径层与会话层分离 → 两套身份、两套定时器、靠位标志互通；这是 Tailscale 能在不改 WireGuard 的前提下演进的原因，也是复杂度的来源。
- Tailscale 已选择"只做前向安全的后量子"，认证留待以后；这是一个明确的、有理由的折中（截获威胁比伪造威胁更紧迫）。
