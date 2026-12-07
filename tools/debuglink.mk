
# The debugging plugin (plugins/debuglink), below the Bluetooth one. Appended to xsdk's Makefile by tools/build_debuglink.sh.
DEBUGLINK_MODULE_BASE := 0x91430000
DEBUGLINK_MODULE_END := 0x91440000

$(BUILD)/plugin/debug_module.o: plugins/debuglink/debug_module.c
	@mkdir -p $(@D)
	$(CC) $(PLUGIN_CFLAGS) -c $< -o $@

$(BUILD)/debuglink.elf: $(BUILD)/plugin/debug_module.o $(BUILD)/libxsdk_plugin.a src/xsdk_plugin.ld
	$(CC) -static -nostdlib -T src/xsdk_plugin.ld -Wl,--defsym=xsdk_plugin_base=$(DEBUGLINK_MODULE_BASE) \
		-Wl,-Map,$(BUILD)/debuglink.map -o $@ $(BUILD)/plugin/debug_module.o $(BUILD)/libxsdk_plugin.a -lc -lgcc
	$(OBJDUMP) -d $@ | $(PYTHON) tools/check_plugin.py
	@end=$$($(SIZE) -A -d $@ | awk '$$1 ~ /^\./ && NF == 3 && $$2 + $$3 > end { end = $$2 + $$3 } END { print end }'); \
	if [ "$$end" -ge $$(($(DEBUGLINK_MODULE_END))) ]; then \
		printf 'debuglink.elf ends at 0x%X, at or past %s\n' "$$end" $(DEBUGLINK_MODULE_END) >&2; rm -f $@; exit 1; fi; \
	printf 'debuglink.elf: image %s to 0x%X, below %s\n' $(DEBUGLINK_MODULE_BASE) "$$end" $(DEBUGLINK_MODULE_END)

$(BUILD)/debuglink.xex: $(BUILD)/debuglink.elf tools/elf2xex.py
	$(PYTHON) tools/elf2xex.py --dll $(DEBUGLINK_MODULE_BASE) $< $@
