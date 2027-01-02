# make web          builds the version for browsers in manticore/build/web/PureBlood
# make deploy-web   builds it, puts it on pureblood.bauhouse.cc, and checks that the new program is there
#                   It needs a login at Cloudflare: npx wrangler login
# make sdk          writes the SDK for guest devices to build/sdk, and tries it out
# make publish-sdk  does that, and pushes it to github.com/BauhouseConsorxium/pureblood-sdk
SITE := https://pureblood.bauhouse.cc
OUT := manticore/build/web/PureBlood
SDK := https://github.com/BauhouseConsorxium/pureblood-sdk.git

# The compilers of this project, if they are here. The SDK looks only for those of the computer.
export PATH := $(CURDIR)/.toolchain/bin:$(PATH):$(CURDIR)/.toolchain/lld/bin
export PBD_CC ?= $(wildcard $(CURDIR)/.toolchain/clang/bin/clang)

.PHONY: help web deploy-web check-web sdk publish-sdk

help:
	@sed -n '/^#/!q; s/^# //p' Makefile

web:
	manticore/web/build.sh

deploy-web: web
	cd manticore && WRANGLER_SEND_METRICS=false npx wrangler deploy -c web/wrangler.jsonc </dev/null
	@$(MAKE) --no-print-directory check-web

# A new version can take a few seconds to arrive.
check-web:
	@for i in 1 2 3 4 5 6; do \
		if curl -fsS --max-time 60 $(SITE)/pureblood.wasm | cmp -s - $(OUT)/pureblood.wasm; then echo "$(SITE) has this build"; exit 0; fi; \
		sleep 5; \
	done; echo "$(SITE) has another build than $(OUT)"; exit 1

# Everything in the SDK is made from this repository: see sdk/make.py.
sdk:
	python3 sdk/make.py build/sdk
	cd build/sdk && ./pbd.mjs check template-c
	@if command -v blood >/dev/null; then cd build/sdk && ./pbd.mjs check template && ./pbd.mjs check warm; else echo "blood is not in PATH: the devices in Blood were not tried"; fi

publish-sdk: sdk
	sdk/publish.sh $(SDK)
