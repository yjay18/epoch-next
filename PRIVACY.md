# Epoch Next beta · Privacy and limits

Epoch Next is an independent fork of Ladybird for Apple silicon Macs and x86_64
Linux. Sites can break and the app can crash. Keep a backup and use a trusted
browser for sensitive work. This beta does not support extensions or protected
streaming. This guide describes the 0.3.0 source and its defaults. Older builds
use a different update service.

## Automatic connections

Every host you contact can see your network address and request time. Hosts and
their delivery services may keep logs. In Settings, **Allow automatic service
connections** pauses or resumes the two services below. It leaves individual
choices intact. Browsing, suggestions and actions you request have separate controls.

- **Update checks start on.** Automatic jobs wait for the first web page to load.
  The first launch waits before checking. The default interval is four hours and a
  restart can trigger an earlier check. Epoch Next requests the latest release index
  from `github.com/yjay18/epoch-next`. GitHub can redirect to a versioned release
  and `release-assets.githubusercontent.com`. The initial request includes the
  browser version, OS family and major version, processor architecture, installation
  type and flags for a new installation or a new day, week or month. The request
  uses a browser identification header without cookies or a unique installation ID.
  The usage flags go only on the initial request. Switch off **Update checks** in
  Welcome or Settings. Manual checks still contact GitHub. Opening release notes
  or choosing an update requests the corresponding files. On macOS, Sparkle
  fetches the signed appcast and update archive from GitHub for installation.
- **Blocking and filter list updates start off.** Enabling blocking in Welcome
  downloads the default lists and enables background refresh. The host sees a
  list request and browser identification header. The default lists come from
  `easylist.to`, `ublockorigin.github.io`, `pgl.yoyo.org` and
  `malware-filter.gitlab.io`. Other built-in lists use hosts including
  `easylist-downloads.adblockplus.org`, `abpvn.com`, `raw.githubusercontent.com`,
  `secure.fanboy.co.nz`, `stanev.org` and `zoso.ro`. Custom subscriptions contact
  their configured addresses. Disable **Filter list updates** to stop automatic
  checks. Disable a subscription to stop including it in refreshes. Adding,
  enabling or manually refreshing lists can request them even when background
  services are paused.

## Browsing and typing

- Pages, restored tabs, previews, downloads, embedded media, redirects and page
  resources contact the sites they use. These requests can include cookies,
  identifiers, referring addresses and information you enter. Close unused tabs
  and panels, disable session restoration if unwanted and manage site permissions
  and stored data in Settings. Private windows still make network requests.
- Name lookups use the system DNS resolver unless you choose another in **DNS**.
  The resolver receives hostnames. A missing certificate in a chain can cause a
  request for an intermediate certificate at an issuer address supplied by the
  certificate. There is no separate switch for that lookup. Avoid loading the
  destination to avoid those requests.
- A fresh profile has no search engine selected and suggestions are off. Choosing
  an engine in Welcome turns on suggestions where supported. The provider can
  receive typed text **before you press Enter**. Turn off **Show search suggestions**
  to keep remote suggestions off. Local matches use tabs, history and engagement.
  A submitted search still sends the query to the chosen engine. Bangs and site
  shortcuts send it to their target site. Custom engines use the URLs you configure.
  When Chat is off, supported searches open AI-free results, including the
  `noai.search.brave.com` and `noai.duckduckgo.com` variants.

| Built-in engine | Search host | Suggestion host |
| --- | --- | --- |
| Bing | `www.bing.com` | `www.bing.com` |
| Brave | `search.brave.com` | `search.brave.com` |
| DuckDuckGo | `duckduckgo.com` | `duckduckgo.com` |
| Ecosia | `ecosia.org` | `ac.ecosia.org` |
| Google | `www.google.com` | `www.google.com` |
| Kagi | `kagi.com` | `kagisuggest.com` |
| Mojeek | `www.mojeek.com` | None |
| Qwant | `www.qwant.com` | `api.qwant.com` |
| Startpage | `startpage.com` | `www.startpage.com` |
| Yahoo | `search.yahoo.com` | `search.yahoo.com` |
| Yandex | `yandex.com` | `suggest.yandex.com` |

## Optional connections

- **Panels** open websites. Presets include `web.whatsapp.com`, `www.linkedin.com`,
  `x.com`, `www.instagram.com` and `www.messenger.com`. Each can load further
  resources and use account cookies. Close the site to stop using it.
- **Research and Ghost** can visit addresses you approve. A Ghost page runs
  scripts in a temporary session and can see text as it is entered. Hiding or
  pausing a task leaves its page alive. End the task to close it. A one-time
  connection to an outside tool uses a local socket. The client can forward
  shared material elsewhere. Only connect a trusted client and use **Disconnect**
  to end access.
- **Chat** contacts the provider on **Find models** or **Send**. Model lookup
  requests the provider’s catalogue. A message can include conversation history,
  the model, your question and page excerpts or memories you approve for that
  request. The provider receives its authentication details and may log, retain
  or bill for requests. Review its terms before use. Turn off Chat in `/models`.
  This retains saved chats and keys. Remove them separately. Provider keys use
  the macOS Keychain or Linux Secret Service. Replies can quote shared text.
- **Attachments** send approved excerpts from text files and PDFs, or an approved
  picture stripped of metadata, with the current request. The provider does not
  receive the local filename or path. PDFs are converted to text locally.
- **Image generation** sends your `/image` description to OpenAI or Google Gemini,
  depending on your selected provider. Generated images are saved in the local
  profile under `chat/images/`.
- **Restyle** sends your instructions and a bounded outline of the page to the
  Chat provider after approval. The outline includes the host, element tags,
  IDs, classes, landmark roles, main colours and font sizes. It excludes page
  text, form values and full URLs.
- **Agent mode** sends your `/do` instruction and tool results to the Chat provider.
  This can include text captured from eligible pages by `read_page`. Review the
  page preview when asked for approval. Page access depends on the tab, site and
  permissions granted for the task.
- The local option, Ollama, uses `127.0.0.1:11434`. The hosted options use
  `api.anthropic.com`, `api.openai.com`, `openrouter.ai`,
  `generativelanguage.googleapis.com`, `api.deepseek.com`, `api.mistral.ai`,
  `api.groq.com`, `api.cerebras.ai`, `opencode.ai` or `api.commandcode.ai`.
  The service running on your device controls any further connections it makes.

## Reports and contact

Crash reporting defaults to **Ask me**. Reports stay on your device for review.
Choose **Never send** to stop saving new crash reports. A submitted crash report
can include the reviewed diagnostics, stack information, system and build
details, your description and any page address you supply. A site compatibility
report includes the page address, description, browser, display and system details
and diagnostics. Optional page dumps, platform details and screenshots can reveal
personal information. Review everything before sending or close the form to decline.

Both forms request a challenge at `epochbrowser.vercel.app/api/v1/challenges` using
a digest of the submission manifest, then submit the report and attachments to
`epochbrowser.vercel.app/api/v1/reports`. The service uses private Vercel Blob
records for rate limits and retries. Resend delivers reports to the maintainer
by email. Cancelling or deleting a local report cannot recall a delivered copy.
Delivered reports are deleted 12 months after they arrive. Hosting logs follow
Vercel's and Resend's own retention periods.

[yjay18](https://github.com/yjay18) on GitHub publishes Epoch Next and decides how
reports are used. They are read to fix the browser and to answer you.

Opening the GitHub bug form sends platform, architecture, commit and build
settings to GitHub in the link. Submitted public issues can be read by anyone.
Use [GitHub’s private reporting form](https://github.com/yjay18/epoch-next/security/advisories/new)
for privacy questions, to ask what is held about you, deletion requests and security issues. Keep report references,
addresses, screenshots and other identifiers out of public issues.

## Local data and recovery

Epoch Next was formerly called Dot Next.

- Regular profiles keep settings, history, cookies, site data, bookmarks,
  sessions and saved work on your device. The data folder is `EpochNext`.
  On Linux, Epoch Next uses `EpochNext` subdirectories under the XDG data, config,
  cache and runtime directories. Notes, drawings, Reader articles, highlights,
  Spaces, chats and some rolling backups can outlast a history clear.
  Remove saved items separately. Profile files can contain readable personal
  data. Anyone with access to your account or backups may be able to read it.
- Saved passwords live in `passwords/vault.dnp` inside the profile, encrypted
  and authenticated with XChaCha20-Poly1305. The key stays in the macOS Keychain
  or Linux Secret Service. Linux password saving requires an available Secret
  Service. A page can read any login you choose to fill.
- **Voice on macOS** recognises speech on the device. Raw audio stays local.
  Dictation types the text into the focused field. Sending a dictated message
  in Chat shares its text with the selected provider.
- Recall searches local material. Its optional **Page archive** starts off.
  Once enabled and unlocked with the macOS Keychain or Linux Secret Service,
  it can save article text after 20 seconds of foreground reading. The default
  is 90 days. Exclude domains, pause collection or use **Erase archive**
  separately from clearing history.
  Chat memories have a separate erase control.
- Import reads the Epoch Browser profile you select and saves copies of the
  selected data. No passwords are imported. Closing the import can leave
  completed batches in place. Check what arrived before retrying.
  **Fill logins saved in Epoch Browser** starts off. If enabled, a fill can
  request Keychain access to read Epoch Browser’s vault. A selected top-level
  page on the matching origin can read the filled values. Turn the link off
  in Epoch Next settings to stop access. **Open link in Epoch Browser** passes the
  address to that app, including any sensitive query or fragment text.
- Downloaded and exported files stay where you saved them. A crash can interrupt
  temporary profile cleanup. Quit before copying a profile, keep the original
  intact, and restore a backup into a separate compatible copy if needed.
  Avoid opening a newer profile with an older browser.
