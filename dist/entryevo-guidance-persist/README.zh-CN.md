# EntryNav2 MINI F54 CarPlay HUD / 6WB 仪表导航常驻安装包

> **兼容性提示：本程序已支持原厂抬头显示（HUD，`82/00`）及 6WB 液晶仪表（自动探测 `82/00` 与 `82/02` 并自适应分辨率）。**

本目录包含已预编译并校验通过的 ARMv7（`GLIBC_2.4`）车机二进制及无损常驻脚本。
常驻机制复用车机原厂 `aufs_mount.sh` 的 `UpdateLayer1` 叠层，**不修改只读系统分区**，所有文件存放在可写持久分区 `/opt/app/cisu/entryevo-guidance`。

## 包含文件
- `libentryevo_guidance.so`：CarPlay iAP2 RGD 导航（含高速出口号、收费站）与 `0x5204` 车道指引解析库
- `entryevo-guidance-forwarder`：独立 MOST Packetizer（`channel=2` + `vmostMostPacketizerFlush`）HUD / 6WB 仪表渲染转发进程
- `f54-most-probe`：独立 HUD 探测/点亮诊断工具
- `carplay-wrapper.sh`：重启后自动拉起 forwarder 并加载 `libentryevo_guidance.so` 的启动包装脚本
- `install-persist.sh`：一键常驻安装脚本（安装后不立即强制重启，下次车机重启生效）
- `uninstall-persist.sh`：一键完全卸载回滚脚本
- `status-persist.sh`：查看常驻安装与运行状态脚本

## 安装步骤

1. 上传常驻包到车机临时目录并执行安装：
```bash
cd /Users/zhangzishuo/Downloads/entryevo-carplay-guidance/dist
ssh root@169.254.1.0 "mkdir -p /tmp/entryevo-guidance-persist"
scp entryevo-guidance-persist/* root@169.254.1.0:/tmp/entryevo-guidance-persist/
ssh root@169.254.1.0 "sh /tmp/entryevo-guidance-persist/install-persist.sh"
```

2. 重启车机（长按音量旋钮约 25–30 秒，或锁车休眠后再次上电），常驻服务会自动生效。

3. 重启后检查运行状态：
```bash
ssh root@169.254.1.0 "sh /opt/app/cisu/entryevo-guidance/status-persist.sh"
```

## 临时禁用 / 一键卸载

- **临时禁用（保留文件，下次重启按原厂启动）**：
```bash
ssh root@169.254.1.0 "touch /opt/app/cisu/entryevo-guidance/disabled && sync"
```
- **完全卸载恢复原厂**：
```bash
ssh root@169.254.1.0 "sh /opt/app/cisu/entryevo-guidance/uninstall-persist.sh"
```
