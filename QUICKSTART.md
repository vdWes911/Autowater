# 🚀 Quick Start - SPIFFS Setup Complete!

## ✅ What Was Done

Your project now uses SPIFFS to store web files separately from firmware.

## 📝 Quick Commands

| What You Want | Command |
|---------------|---------|
| **First time setup** | `pio run -t upload && pio run -t uploadfs` |
| **Update web files only** | `pio run -t uploadfs` |
| **Update firmware only** | `pio run -t upload` |
| **Update everything** | `pio run -t upload && pio run -t uploadfs` |
| **View serial output** | `pio device monitor` |

## ⚡ Next Steps

0. **Add your Wi-Fi details** (once per computer): copy `src/wifi_config.example.h` to
   `src/wifi_config.h` and fill it in. Git ignores that file. Don't share `firmware.bin`,
   because your details are inside it.

1. **Build and upload firmware:**
   ```bash
   pio run -t upload
   ```

2. **Upload web files to SPIFFS:**
   ```bash
   pio run -t uploadfs
   ```

3. **Done!** Access your ESP32's IP address in a browser.

## 📚 Documentation

- **OTA_README.md** - Updating over Wi-Fi, including the first update from the old version
- **web/README.md** - The web interface and its API
- **SPIFFS_README.md** - Background on SPIFFS (file names there are out of date)
- **SPIFFS_IMPLEMENTATION.md** - How SPIFFS was first added (file names there are out of date)

## 🧪 Tests

See [test/README.md](test/README.md). They run on your computer, no controller needed.

## 🔧 Troubleshooting

**Web page won't load?**
- Did you run `pio run -t uploadfs`? (You must do this at least once!)

**"Failed to find SPIFFS partition"?**
- Run `pio run -t upload` to flash firmware with new partition table

**Want to update just the HTML/CSS/JS?**
- Edit files in the `web/` folder (`data/` is generated from it)
- Run `pio run -t uploadfs`
- Refresh browser (no firmware recompile needed!)

---

**Ready to test?** Run these two commands:

```bash
pio run -t upload
pio run -t uploadfs
```

Then access your ESP32's web interface! 🎉

