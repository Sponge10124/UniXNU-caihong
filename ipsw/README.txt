请将你准备构建的官方 Apple IPSW 固件放在此目录下（已加入 .gitignore，不随仓库同步）：

- **目标系统**：iPad Pro 13-inch (M5) (`iPad17,3` / `J820AP`) — **iPadOS 27.0.1 (`24A446`)**
- **推荐文件名**：`ipsw/iPad17,1,iPad17,2,iPad17,3,iPad17,4_27.0.1_24A446_Restore.ipsw`
- **官方下载链接**（详见 `upstream/UniXNU/profiles/os/ipados-27.0.1-24A446/profile.toml`）：
  https://updates.cdn-apple.com/2026FallFCS/6074e110-d48d-40c2-b0e8-b611520941a3/iPad17,1,iPad17,2,iPad17,3,iPad17,4_27.0.1_24A446_Restore.ipsw

本 IPSW 内含以下构建期自动提取并校验的组件（均为本地从用户自备 IPSW 解包，不提交至 Git）：
  1. `KernelCache` -> `kernelcache.decompressed` (arm64e, `sha256=38e6d9fa...`)
  2. `DeviceTree` -> `DeviceTree.j820ap.im4p` (用于校验 `builtin-mics=4` / `acoustic-id=2029`)
  3. `OS` (`043-68950-668.dmg.aea` -> `043-68950-668.dmg`, `UUID=2F8E6EED-68D5-4261-B8A3-12571BAA2DD4`)
  4. `Cryptex1,SystemOS` (`043-69086-713.dmg.aea` -> `043-69086-713.dmg`, `UUID=F914C62A-AD00-47C6-8281-5746291C339A`)
  5. `Cryptex1,AppOS` (`043-69297-793.dmg`, 非加密，用于 Safari 设置完整恢复)
  6. `StaticTrustCache`、`Cryptex1,SystemTrustCache`、`Cryptex1,AppTrustCache`
