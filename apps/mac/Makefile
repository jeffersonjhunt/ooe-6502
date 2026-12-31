# The Mac app's release (docs/mac-releasing.md): a universal, Developer ID-signed, notarized DMG, built on a Mac from
# a clean detached checkout at the release commit. In the shape of Solitaire's Makefile (archive, export, the check),
# with a DMG, notarization and stapling where Solitaire uploads to App Store Connect.
#
#   make release              archive export dmg check notarize staple check-notarized sha256
#   make adhoc                an ad-hoc signed universal build, its DMG and the audit's non-signature checks: no
#                             Apple account touched (SIGN=adhoc)
#
# The tests, as the Mac runner runs them (.gitea/workflows/mac.yaml; README.md, "Testing"), ad hoc, no Apple account:
#
#   make gate                 test, then test-card: the Mac workflow's default command
#   make test                 OOEKitTests and OOEUITests (scheme OneOffEmulator, Debug)
#   make test-card            OOEOO2CardUITests (scheme OODOSCard, Release) on CARD (default: the card the published
#                             pointer names, by its URL and sum); UI_APP drives another app
#   make test-candidate       test-card driving the app in the DMG at DMG_URL (DMG_SHA256: its sum), not the one built
#
# Everyday builds and tests at a desk can stay the apple-xcodebuild skill's (README.md, "Building").

VERSION := $(shell sed -n 's/^ *MARKETING_VERSION: *"\(.*\)"/\1/p' project.yml)

PROJECT  := OneOffEmulator.xcodeproj
SCHEME   := OneOffEmulator
PRODUCT  := OOE6502
# The app's name in the DMG: its display name. A bundle's folder name isn't part of its signature.
APP_NAME := One Off Emulator
DMG_BASE := OneOffEmulator-$(VERSION)

# The XcodeGen pinned in .xcodegen-version, as the apple-xcodebuild skill builds it (its cache); run the skill's
# xc-build.py once on a Mac that hasn't one.
# Else the one on PATH when it is that version (the Mac runner's guest has it in /usr/local/bin).
XCODEGEN_VERSION := $(shell cat .xcodegen-version)
XCODEGEN ?= $(or $(firstword $(wildcard $(HOME)/Library/Caches/apple-xcodebuild/xcodegen/$(XCODEGEN_VERSION)-*/bin/xcodegen)),$(shell \
              x=$$(command -v xcodegen) && "$$x" --version 2>/dev/null | grep -qx 'Version: $(XCODEGEN_VERSION)' && echo "$$x"))

# Signing, per developer and per Mac, as Solitaire's: the team from the gitignored .devteam (or DEV_TEAM=), and over
# SSH a signing keychain and an App Store Connect API key from api.env (ASC_KEY_ID, ASC_ISSUER_ID, ASC_KEY_PATH,
# SIGNING_KEYCHAIN, SIGNING_KEYCHAIN_PASS_FILE). Nothing here prints them.
# The team file is apps/mac/.devteam, else the repository root's: where the apple-xcodebuild skill's xc-remote.py
# links the Mac build host's clone's (docs/mac-releasing.md). The team reaches a recipe only from the environment
# ("$$DEV_TEAM"), never in its text, so make's echo of a line (and make -n) never shows it; xcodebuild's own echo of
# its settings and the audit's lines go through tools/hide-team.sh (ooe-6502 issue 171).
DEV_TEAM ?= $(shell cat .devteam 2>/dev/null || cat ../../.devteam 2>/dev/null)
export DEV_TEAM
HIDE_TEAM := TEAM="$$DEV_TEAM" tools/hide-team.sh
ASC_ENV  ?= $(HOME)/.config/appstoreconnect/api.env
-include $(ASC_ENV)
ifneq ($(strip $(ASC_KEY_ID)),)
  ASC_AUTH := -authenticationKeyPath "$(ASC_KEY_PATH)" -authenticationKeyID $(ASC_KEY_ID) \
              -authenticationKeyIssuerID $(ASC_ISSUER_ID)
  NOTARY_AUTH := --key "$(ASC_KEY_PATH)" --key-id $(ASC_KEY_ID) --issuer $(ASC_ISSUER_ID)
endif
ifneq ($(strip $(SIGNING_KEYCHAIN)),)
  # The password is read by the shell at run time, so make never prints it.
  UNLOCK := security unlock-keychain -p "$$(cat "$(SIGNING_KEYCHAIN_PASS_FILE)")" "$(SIGNING_KEYCHAIN)" &&
  KEYCHAIN_FLAG := OTHER_CODE_SIGN_FLAGS="--keychain $(SIGNING_KEYCHAIN)"
  KEYCHAIN_OPT := --keychain "$(SIGNING_KEYCHAIN)"
endif

# SIGN=developer-id (the release) or adhoc (no Apple account: for the audit's other checks).
# EXPORT_SIGNING=manual signs with a Developer ID Application identity held in the signing keychain, the app and the
# DMG alike, with no provisioning. EXPORT_SIGNING=automatic is Solitaire's way (team signing, -allowProvisioningUpdates
# with the API key), which would have Xcode use or create a cloud-managed Developer ID certificate; codesign can't
# sign the DMG with that one, so the DMG still needs a local identity (docs/mac-releasing.md, "Signing").
SIGN           ?= developer-id
EXPORT_SIGNING ?= manual
DEVID          ?= Developer ID Application

RELEASE_DIR  := build/release
BUILD_NUMBER ?= $(shell date -u +%Y%m%d%H%M)
ARCHIVE      := $(RELEASE_DIR)/$(PRODUCT).xcarchive
EXPORT_DIR   := $(RELEASE_DIR)/export
STAGE        := $(RELEASE_DIR)/dmg
DMG          := $(RELEASE_DIR)/$(DMG_BASE).dmg
# Universal, Release, the hardened runtime (project.yml).
RELEASE_XCB  := xcodebuild -project $(PROJECT) -scheme $(SCHEME) -configuration Release \
                -destination 'generic/platform=macOS' ARCHS="arm64 x86_64" ONLY_ACTIVE_ARCH=NO

ifeq ($(SIGN),adhoc)
  ARCHIVE_SIGN := CODE_SIGN_IDENTITY=- CODE_SIGN_STYLE=Manual
  APP := $(ARCHIVE)/Products/Applications/$(PRODUCT).app
else ifeq ($(EXPORT_SIGNING),automatic)
  ARCHIVE_SIGN := CODE_SIGN_STYLE=Automatic DEVELOPMENT_TEAM="$$DEV_TEAM" $(KEYCHAIN_FLAG) -allowProvisioningUpdates $(ASC_AUTH)
  APP := $(EXPORT_DIR)/$(PRODUCT).app
else
  ARCHIVE_SIGN := CODE_SIGN_STYLE=Manual CODE_SIGN_IDENTITY="$(DEVID)" DEVELOPMENT_TEAM="$$DEV_TEAM" $(KEYCHAIN_FLAG)
  APP := $(EXPORT_DIR)/$(PRODUCT).app
endif
CHECK := VERSION=$(VERSION) TEAM="$$DEV_TEAM" SIGN=$(SIGN) tools/check-release.sh

.PHONY: help generate archive export dmg check notarize staple check-notarized sha256 release adhoc clean \
        need-team need-asc need-xcodegen need-clean gate test test-card test-candidate

help: ## Show the targets
	@grep -hE '^[a-zA-Z_-]+:.*## ' $(MAKEFILE_LIST) | awk 'BEGIN{FS=":.*## "}{printf "  %-16s %s\n", $$1, $$2}'

generate: need-xcodegen ## Generate the .xcodeproj from project.yml
	$(XCODEGEN) generate --quiet

archive: need-clean generate ## The universal Release archive (build number: UTC time), signed per SIGN
ifneq ($(SIGN),adhoc)
	@$(MAKE) --no-print-directory need-team
endif
	@rm -rf $(RELEASE_DIR) && mkdir -p $(RELEASE_DIR) && echo $(BUILD_NUMBER) > $(RELEASE_DIR)/build-number
	@git rev-parse HEAD > $(RELEASE_DIR)/commit
	@echo ">> archiving $(VERSION) ($(BUILD_NUMBER)), $(SIGN), at $$(cat $(RELEASE_DIR)/commit)"
	{ $(UNLOCK) $(RELEASE_XCB) -archivePath $(ARCHIVE) CURRENT_PROJECT_VERSION=$(BUILD_NUMBER) $(ARCHIVE_SIGN) archive \
	  2>&1; echo $$? > $(RELEASE_DIR)/archive.rc; } | $(HIDE_TEAM) > $(RELEASE_DIR)/archive.log; \
	  [ "$$(cat $(RELEASE_DIR)/archive.rc)" = 0 ] || { tail -30 $(RELEASE_DIR)/archive.log; exit 1; }
	@echo ">> archived: $(ARCHIVE)"

export: need-team ## Export the archive as Developer ID (method developer-id), then the app's check
	@test -f $(RELEASE_DIR)/build-number || { echo "Run make archive first."; exit 1; }
ifeq ($(EXPORT_SIGNING),automatic)
	@$(MAKE) --no-print-directory need-asc
	@printf '%s\n' '<?xml version="1.0" encoding="UTF-8"?>' \
	  '<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">' \
	  '<plist version="1.0"><dict>' \
	  '<key>method</key><string>developer-id</string><key>destination</key><string>export</string>' \
	  '<key>teamID</key><string>'"$$DEV_TEAM"'</string><key>signingStyle</key><string>automatic</string>' \
	  '</dict></plist>' > $(RELEASE_DIR)/ExportOptions.plist
	rm -rf $(EXPORT_DIR)
	{ $(UNLOCK) xcodebuild -exportArchive -archivePath $(ARCHIVE) -exportPath $(EXPORT_DIR) \
	  -exportOptionsPlist $(RELEASE_DIR)/ExportOptions.plist -allowProvisioningUpdates $(ASC_AUTH) \
	  2>&1; echo $$? > $(RELEASE_DIR)/export.rc; } | $(HIDE_TEAM) > $(RELEASE_DIR)/export.log; \
	  [ "$$(cat $(RELEASE_DIR)/export.rc)" = 0 ] || { tail -20 $(RELEASE_DIR)/export.log; exit 1; }
else
	@printf '%s\n' '<?xml version="1.0" encoding="UTF-8"?>' \
	  '<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">' \
	  '<plist version="1.0"><dict>' \
	  '<key>method</key><string>developer-id</string><key>destination</key><string>export</string>' \
	  '<key>teamID</key><string>'"$$DEV_TEAM"'</string><key>signingStyle</key><string>manual</string>' \
	  '<key>signingCertificate</key><string>$(DEVID)</string>' \
	  '</dict></plist>' > $(RELEASE_DIR)/ExportOptions.plist
	rm -rf $(EXPORT_DIR)
	{ $(UNLOCK) xcodebuild -exportArchive -archivePath $(ARCHIVE) -exportPath $(EXPORT_DIR) \
	  -exportOptionsPlist $(RELEASE_DIR)/ExportOptions.plist \
	  2>&1; echo $$? > $(RELEASE_DIR)/export.rc; } | $(HIDE_TEAM) > $(RELEASE_DIR)/export.log; \
	  [ "$$(cat $(RELEASE_DIR)/export.rc)" = 0 ] || { tail -20 $(RELEASE_DIR)/export.log; exit 1; }
endif
	$(CHECK) --app "$(APP)" $$(cat $(RELEASE_DIR)/build-number)

dmg: ## The DMG: the app, Applications, LICENSE, TRADEMARKS.md and the third-party notices (signed unless adhoc)
	@test -d "$(APP)" || { echo "No $(APP): run make archive$(if $(filter adhoc,$(SIGN)),, export) first."; exit 1; }
	rm -rf $(STAGE) $(DMG) && mkdir -p "$(STAGE)/Third-Party Notices"
	ditto "$(APP)" "$(STAGE)/$(APP_NAME).app"
	ln -s /Applications "$(STAGE)/Applications"
	cp ../../LICENSE "$(STAGE)/LICENSE.txt"
	cp ../../TRADEMARKS.md "$(STAGE)/TRADEMARKS.md"
	cp ../../licenses/mos6502_LICENSE ../../licenses/minimp3_LICENSE "$(STAGE)/Third-Party Notices/"
	cp ../../oo1/1.0/LICENSE-CC-BY-SA-4.0.txt "$(STAGE)/Third-Party Notices/font_LICENSE-CC-BY-SA-4.0.txt"
	cp ../../oo1/1.0/LICENSE-gwbasic.txt "$(STAGE)/Third-Party Notices/gwbasic_LICENSE.txt"
	hdiutil create -quiet -volname "$(APP_NAME) $(VERSION)" -srcfolder $(STAGE) -fs HFS+ -format UDZO -ov $(DMG)
ifneq ($(SIGN),adhoc)
	$(UNLOCK) codesign --sign "$(DEVID)" $(KEYCHAIN_OPT) --timestamp $(DMG)
endif
	@echo ">> $(DMG)"

check: ## The bundle audit on the DMG's app and contents (tools/check-release.sh)
	@test -f $(DMG) || { echo "No $(DMG): run make dmg first."; exit 1; }
	$(CHECK) --dmg $(DMG) $$(cat $(RELEASE_DIR)/build-number)

notarize: need-asc ## Submit the DMG to Apple's notary service and wait (API key)
	@test "$(SIGN)" != adhoc || { echo "An ad-hoc build isn't notarized."; exit 1; }
	@echo ">> notarytool submit $(DMG) --wait (the API key from api.env, not echoed)"
	@xcrun notarytool submit $(DMG) $(NOTARY_AUTH) --wait --output-format json > $(RELEASE_DIR)/notary.json; \
	  st=$$?; cat $(RELEASE_DIR)/notary.json; echo; \
	  id=$$(plutil -extract id raw $(RELEASE_DIR)/notary.json 2>/dev/null); \
	  [ -n "$$id" ] && xcrun notarytool log $$id $(NOTARY_AUTH) $(RELEASE_DIR)/notary-log.json >/dev/null; \
	  grep -q '"status" *: *"Accepted"' $(RELEASE_DIR)/notary.json || { echo "not accepted: $(RELEASE_DIR)/notary-log.json"; exit 1; }; \
	  exit $$st

staple: ## Staple the notarization ticket to the DMG
	xcrun stapler staple $(DMG)

check-notarized: ## Gatekeeper on the DMG, the staple, and a run of the app from a quarantined copy (quit after)
	$(CHECK) --notarized $(DMG)

sha256: ## The DMG's sha256, beside it (the .sha256 the site's S3 path carries)
	cd $(RELEASE_DIR) && shasum -a 256 $(DMG_BASE).dmg > $(DMG_BASE).dmg.sha256 && cat $(DMG_BASE).dmg.sha256

release: archive export dmg check notarize staple check-notarized sha256 ## The whole release, up to the DMG and its sum

adhoc: ## An ad-hoc universal build, its DMG and the audit (no signature checks): no Apple account
	$(MAKE) --no-print-directory SIGN=adhoc archive dmg check

# --- the tests (README.md, "Testing") ----------------------------------------------------------------------------
# Ad hoc (no identity, no team, no account): what a Mac runner's guest can do, and the app has no entitlements to
# lose. Each scheme's result bundle is build/test/<name>.xcresult; tools/test-summary.py prints its counts and
# failures. A failing scheme fails the target; `gate` runs test-card even after test fails (make -k), so one run
# says both.
TEST_DIR  := build/test
TEST_XCB  := xcodebuild -project $(PROJECT) -destination 'platform=macOS' -derivedDataPath $(TEST_DIR)/derived \
             CODE_SIGN_IDENTITY=- CODE_SIGN_STYLE=Manual DEVELOPMENT_TEAM=
# The pointer the app reads (Kit/OO2Card.swift): CARD and CARD_SHA256 default to the card it names, by URL.
OODOS_LATEST ?= https://assets.oneoffendeavors.com/oo-2/oodos/latest.json
CARD         ?=
CARD_SHA256  ?=
UI_APP       ?=
DMG_URL      ?=
DMG_SHA256   ?=
SUMMARY      := python3 -I tools/test-summary.py
# One scheme's run: xcodebuild's whole output in $(TEST_DIR)/<name>.log, and in the job's log as it goes, each test's
# line (XCTest's and Swift Testing's), the card checks' findings (OOE-UI) and the errors; then the summary. $(1) is
# the name, $(2) the scheme, $(3) the environment before xcodebuild. Exit: xcodebuild's, or 1 when the summary
# says the tests did not pass.
define RUN_SCHEME
s=0; { $(3) $(TEST_XCB) -scheme $(2) -resultBundlePath $(TEST_DIR)/$(1).xcresult test 2>&1; \
  echo $$? > $(TEST_DIR)/$(1).rc; } | tee $(TEST_DIR)/$(1).log \
  | grep --line-buffered -E '^(Test Case .*(passed|failed|skipped)|\*\* |.*: error:|OOE-UI )|^[^ ]+ Test .* (passed|failed|skipped)' \
  || true; s=$$(cat $(TEST_DIR)/$(1).rc 2>/dev/null || echo 1); \
  $(SUMMARY) $(TEST_DIR)/$(1).xcresult || s=1; exit $$s
endef

gate: ## The Mac runner's default: test, then test-card (both run; either failing fails it)
	@echo ">> $$(sw_vers -productName) $$(sw_vers -productVersion); $$(xcodebuild -version | head -1); XcodeGen $(XCODEGEN_VERSION)"
	@$(MAKE) --no-print-directory -k test test-card

test: generate ## OOEKitTests and OOEUITests: scheme OneOffEmulator, Debug, ad hoc
	@mkdir -p $(TEST_DIR) && rm -rf $(TEST_DIR)/app.xcresult $(TEST_DIR)/app.rc
	@echo ">> test: scheme OneOffEmulator (Debug)"
	@$(call RUN_SCHEME,app,OneOffEmulator,)

test-card: generate ## OOEOO2CardUITests: scheme OODOSCard, Release, on CARD (default: the published pointer's card)
	@mkdir -p $(TEST_DIR) && rm -rf $(TEST_DIR)/card.xcresult $(TEST_DIR)/card.rc
	@card='$(CARD)' sum='$(CARD_SHA256)'; \
	  if [ -z "$$card" ]; then \
	    curl -fsS --retry 3 -o $(TEST_DIR)/latest.json '$(OODOS_LATEST)' || { echo "test-card: no pointer at $(OODOS_LATEST)"; exit 1; }; \
	    card=$$(plutil -extract url raw $(TEST_DIR)/latest.json) && sum=$$(plutil -extract gzipSha256 raw $(TEST_DIR)/latest.json) \
	      || { echo "test-card: the pointer names no url and gzipSha256"; exit 1; }; \
	    echo ">> test-card: the pointer's card, OODOS $$(plutil -extract version raw $(TEST_DIR)/latest.json) for kit $$(plutil -extract kit raw $(TEST_DIR)/latest.json)"; \
	  fi; \
	  [ -n "$$sum" ] || { echo "test-card: CARD needs CARD_SHA256"; exit 1; }; \
	  echo ">> test-card: scheme OODOSCard (Release), card $$card, $(if $(UI_APP),driving $(UI_APP),the app built)"; \
	  $(call RUN_SCHEME,card,OODOSCard,TEST_RUNNER_OOE_UI_CARD="$$card" TEST_RUNNER_OOE_UI_CARD_SHA256="$$sum" TEST_RUNNER_OOE_UI_APP='$(UI_APP)')

test-candidate: ## test-card driving the app in the DMG at DMG_URL (its sum DMG_SHA256): a beta's or a release's
	@test -n '$(DMG_URL)' -a -n '$(DMG_SHA256)' || { echo "test-candidate: needs DMG_URL and DMG_SHA256"; exit 1; }
	@rm -rf $(TEST_DIR)/candidate && mkdir -p $(TEST_DIR)/candidate/mnt
	curl -fsS --retry 3 -o $(TEST_DIR)/candidate/app.dmg '$(DMG_URL)'
	@echo '$(DMG_SHA256)  $(TEST_DIR)/candidate/app.dmg' | shasum -a 256 -c -
	hdiutil attach -quiet -nobrowse -readonly -mountpoint $(TEST_DIR)/candidate/mnt $(TEST_DIR)/candidate/app.dmg
	@s=0; ditto "$(TEST_DIR)/candidate/mnt/$(APP_NAME).app" "$(TEST_DIR)/candidate/$(APP_NAME).app" || s=$$?; \
	  hdiutil detach -quiet $(TEST_DIR)/candidate/mnt; exit $$s
	@codesign -dv "$(TEST_DIR)/candidate/$(APP_NAME).app" 2>&1 | grep -E '^(Identifier|Authority|Timestamp)=' | $(HIDE_TEAM) || true
	@$(MAKE) --no-print-directory test-card UI_APP="$(CURDIR)/$(TEST_DIR)/candidate/$(APP_NAME).app"

need-team:
	@test -n "$$DEV_TEAM" || { echo "Needs the Apple team ID: echo XXXXXXXXXX > .devteam"; exit 1; }
need-asc:
	@test -n "$(strip $(ASC_KEY_ID))" || { echo "Needs App Store Connect API settings in $(ASC_ENV) (docs/mac-releasing.md)."; exit 1; }
need-xcodegen:
	@test -n "$(XCODEGEN)" || { echo "No cached XcodeGen $$(cat .xcodegen-version): run the apple-xcodebuild skill's xc-build.py once."; exit 1; }
# A release is built from a clean checkout: what's in the DMG is the commit it names.
need-clean:
	@test -z "$$(git status --porcelain --untracked-files=normal -- ../.. ':!apps/mac/$(PROJECT)')" \
	  || { [ "$(ALLOW_DIRTY)" = 1 ] && echo ">> the checkout isn't clean (ALLOW_DIRTY=1)"; } \
	  || { echo "The checkout isn't clean: build a release from a clean detached checkout (or ALLOW_DIRTY=1 to try)."; exit 1; }

clean: ## Remove the release's output and the generated project
	rm -rf build $(PROJECT)
