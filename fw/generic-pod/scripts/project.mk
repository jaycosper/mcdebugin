# Quartus selection, passed to CMake when set on the command line or in the environment
#	e.g. make compile QUARTUS_MODE=container
#	QUARTUS_MODE     - AUTO (default), NATIVE, or CONTAINER
#	QUARTUS_IMAGE    - container image (default chriz2600/quartus-lite:23.1.1)
#	CONTAINER_ENGINE - docker (default) or podman
#	QUARTUS_LICENSE  - container mode: license file or port@server (else LM_LICENSE_FILE is used)
CMAKE_ARGS += $(if $(QUARTUS_MODE),-DQUARTUS_MODE=$(QUARTUS_MODE))
CMAKE_ARGS += $(if $(QUARTUS_IMAGE),-DQUARTUS_IMAGE=$(QUARTUS_IMAGE))
CMAKE_ARGS += $(if $(CONTAINER_ENGINE),-DCONTAINER_ENGINE=$(CONTAINER_ENGINE))
CMAKE_ARGS += $(if $(QUARTUS_LICENSE),-DQUARTUS_LICENSE=$(QUARTUS_LICENSE))
# Board selection, cached in _build like the above
#	BOARD            - devkit (default, EK-10M08E144) or pod (pod board, 10M16SAU169)
CMAKE_ARGS += $(if $(BOARD),-DBOARD=$(BOARD))

# create CMake targets for project
init-project:
	@echo "+------------ initialize project ----------------+"
	@mkdir -p _build && cd _build && cmake ../ $(CMAKE_ARGS)
	@echo "+------------------------------------------------+"

# create version target
version : init-project
	@echo "+------------- version --------------------------+"
	@cd _build && make version
	@echo "+------------------------------------------------+"

# create sv lint target
sv-lint : version
	@echo "+--------------- SV lint ------------------------+"
	# The -k option allows SVLint to continue after first failure.
	@cd _build && make -k svlint
	@echo "+------------------------------------------------+"

# create verible-verilog-lint target
verible-lint : version
	@echo "+---------- verible-verilog-lint ----------------+"
	@cd _build && make vlint
	@echo "+------------------------------------------------+"

# create verilator-lint target
verilator-lint : version
	@echo "+---------- verilator-lint ----------------+"
	@cd _build && make lint
	@echo "+------------------------------------------------+"

# create general lint target; pick desired linter, or both
lint: verible-lint sv-lint

# create format target
format : version
	@echo "+-------------- format --------------------------+"
	@cd _build && make format
	@echo "+------------------------------------------------+"

# create project clean target
project-clean:
	@echo "+------------- project-clean -------------------+"
	@echo Removing generated build directory and version file
	@rm -rf _build && rm -f inc/auto_version_pkg.sv
	@echo "+------------------------------------------------+"

.PHONY : version format lint precheck precheck_clean
precheck : version format lint

.PHONY : sim-test
sim-test : init-project
	@echo "+------------- simulation tests -----------------+"
	@cd _build && make sim
	@echo "+------------------------------------------------+"

.PHONY : project-helpfull
project-helpfull : init-project
	@echo "+------------ Full Project Help ----------------+"
	@echo "	The following targets are only available from within the CMake build directory (../_build):"
	@cd _build && make help
	@echo "+------------------------------------------------+"

.PHONY : project-help
project-help :
	@echo "Project Makefile Help"
	@echo "	The following targets are only available from within the CMake build directory (../_build):"
	@echo ""
	@echo "Available Project targets:"
	@echo "	make init-project       - creates and configures CMake targets for the project"
	@echo "	make precheck           - run all precheck tasks (version, format, lint)"
	@echo "	make version            - generate version package"
	@echo "	make format             - format source files"
	@echo "	make lint               - run all linters (verible-verilog-lint, sv-lint)"
	@echo "	make verilator-lint     - run verilator-lint"
	@echo "	make verible-lint       - run verible-verilog-lint"
	@echo "	make sv-lint            - run sv-lint"
	@echo "	make sim-test           - run simulation tests"
	@echo "	make project-clean      - clean up generated files and directories"
	@echo "	make project-helpfull   - display detailed help for project targets"
	@echo ""
	@echo "Quartus selection (compile/program): native install if found, else container image"
	@echo "	make compile QUARTUS_MODE=native|container|auto   (remembered in _build until clean)"
	@echo "	QUARTUS_IMAGE=<image>  CONTAINER_ENGINE=docker|podman  QUARTUS_LICENSE=<file|port@server>"
	@echo "Board (compile/program): make compile BOARD=devkit|pod   (remembered in _build until clean)"
