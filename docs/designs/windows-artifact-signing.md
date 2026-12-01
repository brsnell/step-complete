# Windows code signing with Azure Artifact Signing

Status: ON HOLD (2026-12-01): waiting for the maintainer's business entity (decision 8), planned for
early 2027.

## What

The release workflow signs the Windows packages with **Azure Artifact Signing** (formerly
Trusted Signing), Microsoft's hosted signing service:

- `StepComplete.exe` and every DLL we ship without a valid signature (the OCCT and FreeType
  DLLs from vcpkg) are signed before the portable zip and the installer are built;
- the installer `StepComplete-<version>-windows-x64-setup.exe` and its uninstaller are signed;
- every signature is SHA-256 and timestamped, so it stays valid after the short-lived signing
  certificate expires.

Users see "Verified publisher" with the business's name instead of "Unknown publisher" in
the SmartScreen and UAC prompts. Without the signing settings the packages build unsigned,
as they do today.

## Why

TODOS, Release: "Signing certificates for Windows and macOS". Unsigned Windows packages get
SmartScreen's "Windows protected your PC" warning, and on Windows 11 with Smart App Control
turned on, unsigned DLLs can be blocked outright. The maintainer compared three routes on
2026-12-01:

| | Yearly cost | Signs GitHub downloads | Works in CI | Upkeep |
|---|---|---|---|---|
| OV certificate from a CA (DigiCert, Sectigo, SSL.com) | ~$150–440, plus a cloud key-storage fee for CI | Yes | Only with cloud key storage | Re-verify about every 15 months (certificates are capped at 460 days since 2026-03-01) |
| **Azure Artifact Signing** | **~$120 (Basic, ~$10/month)** | **Yes** | **Yes** | **None after identity validation** |
| Microsoft Store (MSIX, Microsoft signs it) | $0 | No: GitHub downloads stay unsigned | n/a | Store submissions |

Artifact Signing is the cheapest route that signs what users actually download from GitHub
Releases. It needs no hardware token or yearly renewal, and the same account signs any program
the maintainer publishes, not only STEP Complete. The maintainer is in the US, where the service
is offered.

## Decisions

1. **Artifact Signing replaces the PFX path.** `WINDOWS_CERT_PFX_BASE64` and
   `WINDOWS_CERT_PASSWORD` go away. They assume a key file that can be exported, which no
   publicly trusted code-signing certificate has allowed since the CA/Browser Forum required
   hardware-held keys (June 2023). Keeping a second signing path nobody can use is dead code.

2. **Sign inside `build-package.ps1`, with `signtool` and the Artifact Signing dlib.** The
   files to sign appear at different points in the script: the exe and DLLs before they are
   zipped and handed to Inno Setup, the installer after Inno Setup writes it. Microsoft's
   GitHub Action (`azure/artifact-signing-action`) signs a folder in one step, which would
   mean splitting the script around it. Instead the script's existing `Sign-File` function
   calls:

   ```
   signtool sign /v /fd SHA256 /tr http://timestamp.acs.microsoft.com /td SHA256 `
     /dlib <Azure.CodeSigning.Dlib.dll> /dmdf <metadata.json> /d "STEP Complete" <files>
   ```

   `metadata.json` is written at run time from repository variables (`Endpoint`,
   `CodeSigningAccountName`, `CertificateProfileName`). The dlib comes from the
   `Microsoft.ArtifactSigning.Client` NuGet package, at a pinned version, unpacked to
   `RUNNER_TEMP`. Its x64 build is paired with the x64 `signtool` from a recent Windows SDK,
   because the dlib refuses older SDKs: the step checks the version and fails with a clear
   message. One `signtool` call signs a batch of files, to keep the number of signing requests
   low.

3. **The uninstaller is signed too.** Inno Setup builds `unins000.exe` inside the installer, so
   signing the setup exe afterwards leaves the uninstaller unsigned. The `.iss` script gets a
   `SignTool=sc` line and `SignedUninstaller=yes`, and `ISCC` is passed `/Ssc=<signtool
   command>` only when signing is set up. When it isn't, the `SignTool` line is skipped with
   an `#ifdef`, so local builds stay unchanged.

4. **What gets signed: every file we ship that lacks a valid signature.** After `windeployqt`
   and the DLL copy, the script lists the `.exe` and `.dll` files in the staging folder and
   signs those where `Get-AuthenticodeSignature` reports no valid signature. That covers our
   exe and the vcpkg-built OCCT and FreeType DLLs. It leaves the Qt DLLs (signed by The Qt
   Company) and the Visual C++ runtime DLLs (signed by Microsoft) alone. Smart App Control
   checks every DLL a process loads, not only the exe. A release signs about 30–40 files, well
   inside the Basic tier's 5,000 signatures a month.

5. **Sign in with OpenID Connect; no Azure secret is stored in GitHub.** An Entra ID app
   registration has a federated credential that trusts this repository's `release` GitHub
   environment. The Windows release job runs in that environment, with `permissions: id-token:
   write`, and signs in with `azure/login@v2`. The dlib then picks up the Azure CLI's login.
   The app registration holds only the "Artifact Signing Certificate Profile Signer" role on
   the signing account. The values the workflow needs aren't secret, so they are repository
   **variables**, not secrets: `AZURE_TENANT_ID`, `AZURE_CLIENT_ID`, `AZURE_SUBSCRIPTION_ID`,
   `ARTIFACT_SIGNING_ENDPOINT`, `ARTIFACT_SIGNING_ACCOUNT` and `ARTIFACT_SIGNING_PROFILE`.

6. **Only release runs can sign.** The federated credential trusts the `release` environment
   only. That environment's deployment rule allows `v*` tags and manual runs from `main`, so
   pull requests, forks and other branches can't get a token. CI (`ci.yml`) never signs.

7. **When signing is set up, it must succeed.** If the six variables are absent, the script
   prints "signing not configured" and builds unsigned packages, as today. If they are present,
   any signing or verification error fails the run. A release must never go out half-signed
   without anyone noticing. After signing, `signtool verify /pa /all` runs on each signed file.
   The installer smoke test also checks that the installed `StepComplete.exe` and `unins000.exe`
   carry a valid signature whenever signing is set up.

8. **The publisher is a business, not the maintainer's name.** The certificate's subject is the
   validated legal name, shown in the UAC prompt and in each file's Properties > Digital
   Signatures, on every download. An individual identity would publish the maintainer's legal
   name, which the maintainer declined (2026-12-01). So the signing identity is an
   **organization** identity for a business the maintainer plans to register in early 2027.
   Work waits for that.

   **Risk:** a Microsoft Q&A answer (May 2025, not official documentation) says organization
   validation needs at least three years of verifiable business history. If that holds, a new
   business can't use Artifact Signing until about 2030. The fallback is an OV certificate from
   a commercial CA in the business's name, with the CA's cloud key storage so CI can sign
   (for example SSL.com eSigner), at roughly $150–440 a year plus the cloud fee. CAs validate a
   business by its registration, a publicly listed phone number and often a D-U-N-S number,
   not by its age. Only the `signtool` arguments in decision 2 and the sign-in step in decision 5
   change; decisions 3, 4, 6 and 7 stay. Confirm the rule with Microsoft before paying for
   either.

9. **One account for every program.** The Artifact Signing account and certificate profile are
   not tied to STEP Complete. Another repository can sign with the same profile after adding a
   federated credential for its own `release` environment. The monthly fee and the signature
   quota are shared.

## Setup the maintainer does (not code)

1. Create an Azure account and a pay-as-you-go subscription. Billing starts as soon as the
   Artifact Signing account exists.
2. In the subscription, register the `Microsoft.CodeSigning` resource provider and create an
   Artifact Signing account (Basic tier) in a US region. Note its endpoint URI.
3. Request an **organization** identity validation for the business, with its legal name,
   registration and EIN. This can take a few days and may ask for documents.
4. Once it's validated, create a **Public Trust** certificate profile.
5. Create an Entra ID app registration. Add a federated credential for GitHub Actions with
   organization `brsnell`, repository `step-complete`, entity type *Environment* and name
   `release`. Grant it "Artifact Signing Certificate Profile Signer" on the signing account.
6. In the GitHub repository, create the `release` environment with a deployment rule for `v*`
   tags and `main`, and add the six repository variables from decision 5.

A step-by-step version of this list goes in `packaging/README.md` with the implementation.

## Changes

- `packaging/windows/build-package.ps1`: replace the PFX signing with the dlib. Add batch
  signing of unsigned files in the staging folder, signature verification, and the `ISCC /S`
  argument.
- `packaging/windows/stepcomplete.iss`: `SignTool` and `SignedUninstaller` under `#ifdef`.
- `.github/workflows/release.yml`: on Windows, add `environment: release`, `id-token: write`,
  `azure/login@v2` (only when the variables are set), the NuGet download of the dlib and the
  signature check in the installer smoke test. Remove the `WINDOWS_CERT_*` env lines.
- `packaging/README.md`: rewrite the Windows signing rows and add the setup steps above.
- `TODOS.md`: split "Signing certificates for Windows and macOS". Windows moves to this design;
  the Apple Developer ID stays open.
- `CHANGELOG.md`: "Windows packages are signed" under Unreleased, once a signed release has
  gone out.

## Testing

Signing can't run in pull-request CI (decision 6), so:

- **Unsigned path (CI and local builds):** without the variables, `build-package.ps1` must
  produce the same packages as today. The existing release smoke test covers this on a manual
  run from the branch.
- **Signed path:** after setup, a manual `workflow_dispatch` run of Release from `main`
  produces signed artifacts without publishing a release. Check them on a real Windows machine:
  run the installer, which should show the publisher's name and no "Unknown publisher" in UAC;
  open Properties > Digital Signatures on the exe, a DLL and the uninstaller; then uninstall.
  SmartScreen may still warn on the first downloads until the certificate builds reputation.
  That isn't a failure.

## Out of scope

- **macOS signing and notarization.** It already works once the Apple secrets exist; buying the
  Developer ID is a separate decision (TODOS).
- **An MSIX package or a Microsoft Store listing.** Artifact Signing can sign an MSIX later,
  provided the manifest's `Publisher` matches the certificate subject. That is its own design if
  it's wanted.
- **Signing Linux AppImages.**
- **Signing CI builds or nightly builds.**
