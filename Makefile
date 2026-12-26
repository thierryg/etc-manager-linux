# Shortcuts for the usual CMake commands. Run "make help" for the list.
BUILD_DIR  ?= build
BUILD_TYPE ?= Release
JOBS       ?= $(shell nproc)
CMAKE_ARGS ?=
IMAGE      ?= debian:12

.DEFAULT_GOAL := build
.PHONY: help configure build test sanitize coverage screenshots format lint container systemd install uninstall clean

help: ## Show this help
	@awk -F ':.*## ' '/^[a-z]+:.*## / { printf "  %-12s %s\n", $$1, $$2 }' $(MAKEFILE_LIST)

configure: ## Generate the build system
	cmake -S . -B $(BUILD_DIR) -DCMAKE_BUILD_TYPE=$(BUILD_TYPE) $(CMAKE_ARGS)

build: configure ## Build the programs and the tests
	cmake --build $(BUILD_DIR) --parallel $(JOBS)

test: build ## Run every test
	ctest --test-dir $(BUILD_DIR) --parallel $(JOBS) --output-on-failure

sanitize: ## Run the tests with AddressSanitizer and UBSan
	$(MAKE) test BUILD_DIR=$(BUILD_DIR)-asan BUILD_TYPE=Debug CMAKE_ARGS=-DETCMGR_SANITIZERS=ON

coverage: ## Measure the test coverage (needs lcov)
	$(MAKE) test BUILD_DIR=$(BUILD_DIR)-coverage BUILD_TYPE=Debug CMAKE_ARGS=-DETCMGR_COVERAGE=ON
	lcov --quiet --capture --directory $(BUILD_DIR)-coverage --output-file $(BUILD_DIR)-coverage/all.info
	lcov --extract $(BUILD_DIR)-coverage/all.info '$(CURDIR)/src/*' --output-file $(BUILD_DIR)-coverage/src.info

screenshots: configure ## Regenerate docs/screenshots
	cmake --build $(BUILD_DIR) --parallel $(JOBS) --target screenshots
	$(BUILD_DIR)/tests/screenshots docs/screenshots

format: ## Format the C++ sources
	clang-format -i $$(find src tests -name '*.cpp' -o -name '*.h')

lint: ## Check the shell scripts
	shellcheck -x -S warning scripts/install.sh scripts/uninstall.sh \
		tests/scripts/test_*.sh

container: ## Full installation cycle in a container (IMAGE=debian:12)
	tests/scripts/test_container.sh $(IMAGE)

systemd: ## Test the service with a real systemd in a container
	tests/scripts/test_systemd.sh

install: ## Install the dependencies and the program
	scripts/install.sh

uninstall: ## Undo the installation
	scripts/uninstall.sh

clean: ## Delete the build directories
	rm -rf $(BUILD_DIR) $(BUILD_DIR)-asan $(BUILD_DIR)-coverage
