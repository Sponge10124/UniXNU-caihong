请将你准备移植的 Apple IPSW 固件放在此目录下（已加入 .gitignore，不随仓库同步）：

- **已选定方案：以 `arm64e` iPhone 方案为内核基线，最终目标系统为 M4 iPad Pro 13" (`iPad16,5` / `J720AP`)**
  1. **内核供体 IPSW**：`iPhone17,2`（iPhone 16 Pro Max）的 **iOS 18.6.2 (`22G100`)** IPSW（直接复用 `UniXNU-pong` 已跑通的 `arm64e` / PAC 内核补丁链）；
  2. **目标系统 / 用户态 IPSW**：`iPad16,5`（M4 iPad Pro 13-inch Wi-Fi / `J720AP`）的 **iPadOS 18.6.2 (`22G100`)** IPSW（强烈推荐同 build `22G100`，与内核 syscall/dyld ABI 完全一致；若目标锁死 18.3 则放 `iPad16,5` iPadOS 18.3 IPSW）。

建议在换新工作区后，将上游 `arm64e` 内核参考仓库拉到 `upstream/` 下：
  git clone https://github.com/AGXMX666/UniXNU-pong upstream/UniXNU-pong
