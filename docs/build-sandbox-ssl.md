# SSL errors during `pio run` in the sandbox

## Symptom

`pio run -e metalio_eink4_plus` aborts while the Tool Manager downloads the ESP32 Arduino core:

```
Tool Manager: Installing https://github.com/espressif/arduino-esp32/releases/download/4.0.0-RC1/esp32-core-4.0.0-RC1.tar.xz
SSLError: [SSL: CERTIFICATE_VERIFY_FAILED] certificate verify failed:
self-signed certificate in certificate chain
```

Plain `curl`, `git` and Python `requests` work from the same shell.

## Root cause

1. The sandbox proxy uses a custom CA. Its bundle is `/tmp/sandbox-proxy/sandbox-proxy-ca-bundle.crt`, and the shell
   exports `REQUESTS_CA_BUNDLE` and `SSL_CERT_FILE` pointing at it. That is why ordinary tools work.
2. PlatformIO's `HTTPSession` (`platformio/http.py`) sets `self.verify` from the `enable_proxy_strict_ssl` setting,
   default `True`. `pio settings set enable_proxy_strict_ssl <path>` is not a fix: the setting is a boolean, so the
   path is coerced to `false`. Disabling verification session-wide is overridden anyway, because `requests`'
   `merge_environment_settings()` lets the `REQUESTS_CA_BUNDLE` env var win over `session.verify`.
3. The decisive breakage: pioarduino's `penv_setup` (run by the custom platform pinned in `platformio.ini`) repoints
   `REQUESTS_CA_BUNDLE` and `SSL_CERT_FILE` at its own virtualenv's certifi bundle,
   `~/.platformio/penv/lib/python3.12/site-packages/certifi/cacert.pem`. That bundle does not contain the sandbox
   proxy CA, so every download inside `pio run` fails verification, even though the same download succeeds in a fresh
   Python process outside pio.

## Fix

Append the sandbox proxy CA bundle to the penv's certifi bundle, once per sandbox (redo it if the penv is recreated):

```bash
cat /tmp/sandbox-proxy/sandbox-proxy-ca-bundle.crt \
  >> ~/.platformio/penv/lib/python3.12/site-packages/certifi/cacert.pem
```

Adjust the `python3.12` path segment to the penv's Python version. Duplicated root certificates are harmless. After
this, `pio run -e metalio_eink4_plus` downloads the toolchain and compiles. This is a sandbox-environment fix; no
project files change.

## Other build notes for this sandbox

- Python 3.12 works, though the README says 3.13. Install `platformio==6.2.0` from `requirements.txt` with
  `pip install --user`.
- Run `git submodule update --init --recursive` before the first build; the build applies the patches in `patches/`
  itself.
- The first build downloads the ESP32 toolchain (large) and a full compile can exceed a 10-minute command timeout.
  Run it in the background and poll the log:

  ```bash
  nohup pio run -e metalio_eink4_plus > /tmp/pio-build.log 2>&1 &
  ```

  Later builds are incremental and much faster.
- Check the app image stays under 6,553,600 bytes: `.pio/build/metalio_eink4_plus/firmware.bin`.
- A build is not a finished change: a human tests it on the device.
