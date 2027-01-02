# make web          builds the version for browsers in manticore/build/web/PureBlood
# make deploy-web   builds it, puts it on pureblood.bauhouse.cc, and checks that the new program is there
# It needs a login at Cloudflare: npx wrangler login
SITE := https://pureblood.bauhouse.cc
OUT := manticore/build/web/PureBlood

.PHONY: help web deploy-web check-web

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
