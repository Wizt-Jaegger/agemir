project('agemir', ['c', 'cpp'], version: '1.0.0',
  default_options: ['c_std=c11', 'cpp_std=c++17', 'warning_level=3', 'werror=true'])

cc = meson.get_compiler('c')
gtkmm = dependency('gtkmm-4.0', version: '>=4.10')
adwaita = dependency('libadwaita-1', version: '>=1.4')
threads = dependency('threads')
curl_dep = dependency('libcurl')
m_dep = cc.find_library('m', required: false)
gnome = import('gnome')

cjson_inc = include_directories('third_party/cjson')
cjson = static_library('cjson', 'third_party/cjson/cJSON.c',
  override_options: ['warning_level=1', 'werror=false'],
  include_directories: cjson_inc)
cjson_dep = declare_dependency(link_with: cjson, include_directories: cjson_inc,
  dependencies: [m_dep])

core = static_library('agemir-core', 'agemir_api.c',
  c_args: ['-DOLLAMA_ENABLED=1'],
  dependencies: [cjson_dep, curl_dep, m_dep],
  include_directories: include_directories('.'))
core_dep = declare_dependency(link_with: core,
  dependencies: [cjson_dep, curl_dep, m_dep],
  include_directories: include_directories('.'))

resources = gnome.compile_resources('agemir-resources', 'ui/agemir.gresource.xml',
  source_dir: 'ui', c_name: 'agemir', export: true)

executable('agemir', ['ui/main.cpp', 'ui/main_window.cpp', resources],
  dependencies: [core_dep, gtkmm, adwaita, threads], install: true)

# Retain a direct C CLI build for distributions and terminal-only development.
executable('agemir-cli', 'Agemir.c', c_args: ['-DOLLAMA_ENABLED=1'],
  dependencies: [cjson_dep, curl_dep, m_dep], install: true)

agemir_resource_dir = get_option('datadir') / 'agemir' / 'resources'
install_data('resources/models.txt', 'resources/internet-sources.txt',
  install_dir: agemir_resource_dir)
install_subdir('resources/languages', install_dir: agemir_resource_dir)
install_subdir('resources/templates', install_dir: agemir_resource_dir)
install_subdir('resources/UI_templates_Agents', install_dir: agemir_resource_dir)

windows_smoke = executable('windows-smoke', 'tests/windows_smoke.c',
  dependencies: core_dep)
test('windows-smoke', windows_smoke)

if host_machine.system() != 'windows'
  api_smoke = executable('api-smoke', 'tests/api_smoke.c',
    dependencies: core_dep)
  test('api-smoke', api_smoke)

  api_simulation_smoke = executable('api-simulation-smoke',
    ['tests/api_simulation_smoke.c', 'agemir_api.c'],
    c_args: ['-DOLLAMA_ENABLED=0'],
    dependencies: [threads, cjson_dep, curl_dep, m_dep],
    include_directories: include_directories('.'))
  test('api-simulation-smoke', api_simulation_smoke)

  test_env_probe = executable('test-env-probe',
    'tests/test_env_probe.c',
    c_args: ['-DOLLAMA_ENABLED=0'],
    include_directories: include_directories('.'))
  test('test-env-probe', test_env_probe)

  test_provider = executable('test-provider',
    'tests/test_provider.c',
    c_args: ['-DOLLAMA_ENABLED=1'],
    dependencies: [cjson_dep, curl_dep],
    include_directories: include_directories('.'))
  test('test-provider', test_provider)

  test_provider_sim = executable('test-provider-sim',
    'tests/test_provider.c',
    c_args: ['-DOLLAMA_ENABLED=0'],
    dependencies: [cjson_dep, curl_dep],
    include_directories: include_directories('.'))
  test('test-provider-sim', test_provider_sim)

  test_layered_planner = executable('test-layered-planner',
    'tests/test_layered_planner.c',
    c_args: ['-DOLLAMA_ENABLED=0'],
    dependencies: [cjson_dep, curl_dep],
    include_directories: include_directories('.'))
  test('test-layered-planner', test_layered_planner)

  test_layered_builder = executable('test-layered-builder',
    'tests/test_layered_builder.c',
    c_args: ['-DOLLAMA_ENABLED=1'],
    dependencies: [cjson_dep, curl_dep],
    include_directories: include_directories('.'))
  test('test-layered-builder', test_layered_builder)
endif
