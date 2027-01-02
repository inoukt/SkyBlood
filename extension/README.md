# SkyBlood Companion Bridge (MV3)

Optional real-browser companion extension for SkyBlood. It stays completely inert until you click the toolbar icon on **one specific tab**.

## 3-Step Install (Chrome / Edge / Brave)

1. Open `chrome://extensions` (or `edge://extensions`), enable **Developer mode**, click **Load unpacked**, and select `i:\skyblood\extension`.
2. Copy the shown **Extension ID** and register the Native Messaging host (writes to `HKCU` only — no admin required):
   ```powershell
   skyblood ext-install <EXTENSION_ID>
   ```
3. Click the **SkyBlood Companion Bridge** toolbar icon on any single tab to toggle **ON** (attached) or **OFF** (detached).

## Privacy & Safety

- **Per-tab opt-in:** No `<all_urls>` content scripts. `content.js` is injected on-demand only into the single tab you explicitly attach.
- **No tab leaking:** The `tabs` command only reports the currently attached tab — never your other open tabs.
- **Auto-LOCK:** Incognito tabs and sensitive sites (banking, crypto, tax/government portals, password managers, login/checkout/billing URLs, and internal browser pages) are blocked with a red **LOCK** badge. Navigating an attached tab to a sensitive URL immediately detaches it.
- **Password masking:** Password inputs are masked as `***SENSITIVE***` in snapshots and cannot be filled automatically.
