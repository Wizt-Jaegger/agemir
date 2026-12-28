#include "main_window.hpp"

#include <adwaita.h>
#include <gtkmm/cssprovider.h>
#include <gtkmm/filechoosernative.h>
#include <gtkmm/stylecontext.h>

#include <array>
#include <cstdlib>

namespace {

struct ProviderOption {
    const char* id;
    const char* label;
    const char* default_model;
    const char* base_url_placeholder;
};

constexpr std::array<ProviderOption, 4> kProviders = {{
    {"ollama", "Local Ollama", "", ""},
    {"gemini",
     "Google Gemini",
     "gemini-4-hydrogen",
     "https://generativelanguage.googleapis.com (optional)"},
    {"openai",
     "OpenAI / Compatible",
     "gpt-4o-mini",
     "https://api.openai.com/v1 (optional for OpenAI-compatible)"},
    {"anthropic",
     "Anthropic Claude",
     "claude-sonnet-4-5",
     "https://api.anthropic.com (optional)"},
}};

Gtk::Label* make_label(const Glib::ustring& value, const char* style = "") {
    auto* label = Gtk::make_managed<Gtk::Label>(value);
    label->set_halign(Gtk::Align::START);
    label->set_wrap();
    if (*style) {
        label->add_css_class(style);
    }
    return label;
}

void add_field(Gtk::Box& box, const Glib::ustring& title, Gtk::Widget& widget) {
    box.append(*make_label(title, "field-label"));
    box.append(widget);
}

void style_page(Gtk::Box& box) {
    box.set_margin(28);
    box.add_css_class("page");
    box.set_valign(Gtk::Align::START);
}

Gtk::Button* make_menu_choice(const Glib::ustring& title) {
    auto* button = Gtk::make_managed<Gtk::Button>(title);
    button->add_css_class("menu-choice");
    return button;
}

std::size_t provider_index_for_id(const std::string& id) {
    for (std::size_t i = 0; i < kProviders.size(); ++i) {
        if (id == kProviders[i].id) {
            return i;
        }
    }
    return 0;
}

bool has_line_break(const Glib::ustring& value) {
    return value.find('\n') != Glib::ustring::npos ||
           value.find('\r') != Glib::ustring::npos;
}

}  // namespace

AgemirWindow::AgemirWindow() {
    runtime_ = agemir_runtime_create();
    set_title("Agemir");
    set_default_size(860, 720);

    auto css = Gtk::CssProvider::create();
    css->load_from_resource("/org/agemir/Agemir/agemir.css");
    Gtk::StyleContext::add_provider_for_display(
        get_display(), css, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

    auto* header = Gtk::make_managed<Gtk::HeaderBar>();
    auto* home = Gtk::make_managed<Gtk::Button>("Main menu");
    home->signal_clicked().connect(sigc::mem_fun(*this, &AgemirWindow::show_main));
    header->pack_start(*home);
    unsafe_controls_.push_back(home);
    set_titlebar(*header);

    build_main_page();
    build_run_page();
    build_generate_page();
    build_import_page();
    build_benchmark_page();
    build_settings_page();
    build_feedback_bar();

    stack_.set_vexpand(true);
    stack_.set_hexpand(true);
    root_.append(stack_);
    root_.append(feedback_);
    set_child(root_);

    completed_.connect(sigc::mem_fun(*this, &AgemirWindow::finish_request));
    signal_close_request().connect(
        [this] {
            confirm_close();
            return true;
        },
        false);

    refresh_settings();
    set_status(runtime_ ? "Ready." : "Could not initialize the Agemir C runtime.",
               !runtime_);
    show_main();
}

AgemirWindow::~AgemirWindow() {
    status_poll_.disconnect();
    if (worker_.joinable()) {
        worker_.join();
    }
    agemir_runtime_destroy(runtime_);
}

void AgemirWindow::build_main_page() {
    main_page_.append(*make_label("Agemir", "title"));
    main_page_.append(*make_label("Agentic Engine for Minimal Resources", "subtitle"));

    const std::array<Glib::ustring, 7> labels = {
        "1. Run Agent on Existing Project",
        "2. Generate New Project Template",
        "3. Run Hardware Benchmark",
        "4. Import Filled Project Template",
        "5. Generate Project From a Description",
        "6. Settings",
        "0. Exit",
    };

    for (std::size_t i = 0; i < labels.size(); ++i) {
        auto* button = make_menu_choice(labels[i]);
        switch (i) {
            case 0:
                button->signal_clicked().connect(
                    sigc::mem_fun(*this, &AgemirWindow::show_run));
                break;
            case 1:
                button->signal_clicked().connect(
                    [this] { start(AGEMIR_GENERATE_TEMPLATE); });
                break;
            case 2:
                button->signal_clicked().connect(
                    sigc::mem_fun(*this, &AgemirWindow::show_benchmark));
                break;
            case 3:
                button->signal_clicked().connect(
                    sigc::mem_fun(*this, &AgemirWindow::show_import));
                break;
            case 4:
                button->signal_clicked().connect(
                    sigc::mem_fun(*this, &AgemirWindow::show_generate));
                break;
            case 5:
                button->signal_clicked().connect(
                    sigc::mem_fun(*this, &AgemirWindow::show_settings));
                break;
            case 6:
                button->signal_clicked().connect(
                    sigc::mem_fun(*this, &AgemirWindow::confirm_close));
                break;
        }
        unsafe_controls_.push_back(button);
        main_page_.append(*button);
    }

    style_page(main_page_);
    stack_.add(main_page_, "main");
}

void AgemirWindow::build_run_page() {
    run_page_.append(*make_label("Run Agent on Existing Project", "title"));
    run_page_.append(*make_label(
        "Select a registered project. A later run automatically resumes saved work.",
        "subtitle"));

    projects_.set_selection_mode(Gtk::SelectionMode::SINGLE);
    run_page_.append(projects_);
    unsafe_controls_.push_back(&projects_);

    auto* run_button = Gtk::make_managed<Gtk::Button>("Run selected project");
    run_button->add_css_class("suggested-action");
    run_button->signal_clicked().connect([this] {
        auto* row = projects_.get_selected_row();
        if (!row) {
            alert("Invalid option", "Select a registered project.", true);
            return;
        }
        start(AGEMIR_RUN_PROJECT, row->get_name());
    });
    unsafe_controls_.push_back(run_button);
    run_page_.append(*run_button);

    pause_.set_sensitive(false);
    pause_.signal_clicked().connect(sigc::mem_fun(*this, &AgemirWindow::request_pause));
    run_page_.append(pause_);

    style_page(run_page_);
    stack_.add(run_page_, "run");
}

void AgemirWindow::build_generate_page() {
    generate_page_.append(*make_label("Generate Project From a Description", "title"));

    generated_name_.set_placeholder_text("letters, numbers, _ and -");
    generated_path_.set_placeholder_text("Destination folder");
    generated_path_.set_hexpand(true);

    auto* pick_folder = Gtk::make_managed<Gtk::Button>("Choose folder…");
    pick_folder->signal_clicked().connect(
        [this] { choose_file(generated_path_, true); });
    unsafe_controls_.push_back(pick_folder);

    auto* path_row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
    path_row->append(generated_path_);
    path_row->append(*pick_folder);

    generated_description_.set_wrap_mode(Gtk::WrapMode::WORD_CHAR);
    generated_description_.set_size_request(-1, 150);

    add_field(generate_page_, "Project name", generated_name_);
    add_field(generate_page_, "Project folder", *path_row);
    add_field(generate_page_, "Describe the project", generated_description_);
    generate_page_.append(generated_graphical_);

    auto* create_button = Gtk::make_managed<Gtk::Button>("Generate project");
    create_button->add_css_class("suggested-action");
    create_button->signal_clicked().connect([this] {
        start(AGEMIR_GENERATE_PROJECT,
              generated_path_.get_text(),
              generated_name_.get_text(),
              generated_description_.get_buffer()->get_text(),
              {},
              generated_graphical_.get_active());
    });

    unsafe_controls_.insert(unsafe_controls_.end(),
                            {&generated_name_,
                             &generated_path_,
                             &generated_description_,
                             &generated_graphical_,
                             create_button});
    generate_page_.append(*create_button);

    style_page(generate_page_);
    stack_.add(generate_page_, "generate");
}

void AgemirWindow::build_import_page() {
    import_page_.append(*make_label("Import Filled Project Template", "title"));

    import_template_.set_hexpand(true);
    auto* pick_template = Gtk::make_managed<Gtk::Button>("Choose template file…");
    pick_template->signal_clicked().connect(
        [this] { choose_file(import_template_, false); });
    unsafe_controls_.push_back(pick_template);

    auto* template_row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
    template_row->append(import_template_);
    template_row->append(*pick_template);

    import_path_.set_hexpand(true);
    auto* pick_destination = Gtk::make_managed<Gtk::Button>("Choose folder…");
    pick_destination->signal_clicked().connect(
        [this] { choose_file(import_path_, true); });
    unsafe_controls_.push_back(pick_destination);

    auto* destination_row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
    destination_row->append(import_path_);
    destination_row->append(*pick_destination);

    add_field(import_page_, "Filled template", *template_row);
    add_field(import_page_, "Project folder", *destination_row);

    auto* import_button = Gtk::make_managed<Gtk::Button>("Import project");
    import_button->add_css_class("suggested-action");
    import_button->signal_clicked().connect([this] {
        start(AGEMIR_IMPORT_TEMPLATE,
              import_path_.get_text(),
              {},
              import_template_.get_text());
    });

    unsafe_controls_.insert(unsafe_controls_.end(),
                            {&import_template_, &import_path_, import_button});
    import_page_.append(*import_button);

    style_page(import_page_);
    stack_.add(import_page_, "import");
}

void AgemirWindow::build_benchmark_page() {
    benchmark_page_.append(*make_label("Run Hardware Benchmark", "title"));
    benchmark_page_.append(*make_label(
        "This runs the CLI benchmark with qwen2.5-coder:1.5b. It may start Ollama "
        "and download that model.",
        "subtitle"));

    auto* benchmark_button = Gtk::make_managed<Gtk::Button>("Run benchmark");
    benchmark_button->add_css_class("suggested-action");
    benchmark_button->signal_clicked().connect(
        [this] { start(AGEMIR_RUN_BENCHMARK); });
    unsafe_controls_.push_back(benchmark_button);
    benchmark_page_.append(*benchmark_button);

    style_page(benchmark_page_);
    stack_.add(benchmark_page_, "benchmark");
}

void AgemirWindow::build_settings_page() {
    settings_page_.append(*make_label("Settings", "title"));

    add_field(settings_page_, "Name", user_name_);

    language_.set_model(Gtk::StringList::create(
        {"English", "Español", "Français", "Deutsch", "日本語"}));
    add_field(settings_page_, "Language", language_);

    // Provider section
    provider_section_.add_css_class("provider-section");
    provider_section_.append(*make_label("AI Provider", "section-title"));

    auto provider_labels = Gtk::StringList::create({});
    for (const auto& opt : kProviders) {
        provider_labels->append(opt.label);
    }
    provider_.set_model(provider_labels);
    provider_.property_selected().signal_changed().connect([this] {
        if (!updating_settings_) {
            update_provider_controls();
        }
    });
    add_field(provider_section_, "Provider", provider_);

    // Local Ollama controls
    current_model_.set_halign(Gtk::Align::START);
    current_model_.set_wrap();
    ollama_section_.append(current_model_);
    ollama_section_.append(automatic_model_);

    catalog_model_.set_model(Gtk::StringList::create({}));
    add_field(ollama_section_, "Catalog model", catalog_model_);

    custom_model_.set_placeholder_text("Other Ollama model tag (optional)");
    add_field(ollama_section_, "Other model", custom_model_);
    provider_section_.append(ollama_section_);

    // Online provider controls
    add_field(online_provider_section_, "API base URL", api_base_url_);
    add_field(online_provider_section_, "API model", api_model_);

    api_key_.set_show_peek_icon(true);
    api_key_.property_placeholder_text().set_value(
        "Enter API key (never shown after saving)");
    add_field(online_provider_section_, "API key", api_key_);

    api_key_status_.set_halign(Gtk::Align::START);
    api_key_status_.set_wrap();
    api_key_status_.add_css_class("key-status");
    online_provider_section_.append(api_key_status_);

    api_key_hint_.set_halign(Gtk::Align::START);
    api_key_hint_.set_wrap();
    api_key_hint_.add_css_class("muted");
    api_key_hint_.set_text("Leave blank to keep the existing saved key.");
    online_provider_section_.append(api_key_hint_);

    test_connection_.add_css_class("secondary-action");
    test_connection_.set_halign(Gtk::Align::START);
    test_connection_.signal_clicked().connect(
        sigc::mem_fun(*this, &AgemirWindow::test_provider_connection));
    online_provider_section_.append(test_connection_);

    provider_section_.append(online_provider_section_);
    settings_page_.append(provider_section_);

    auto* save_button = Gtk::make_managed<Gtk::Button>("Save settings");
    save_button->add_css_class("suggested-action");
    save_button->signal_clicked().connect(
        sigc::mem_fun(*this, &AgemirWindow::save_settings));
    settings_page_.append(*save_button);

    unsafe_controls_.insert(unsafe_controls_.end(),
                            {&user_name_,
                             &language_,
                             &provider_,
                             &automatic_model_,
                             &catalog_model_,
                             &custom_model_,
                             &api_base_url_,
                             &api_model_,
                             &api_key_,
                             &test_connection_,
                             save_button});

    style_page(settings_page_);
    settings_scroll_.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    settings_scroll_.set_expand(true);
    settings_scroll_.set_child(settings_page_);
    stack_.add(settings_scroll_, "settings");
}

void AgemirWindow::build_feedback_bar() {
    status_.set_halign(Gtk::Align::START);
    status_.set_wrap();

    auto* feedback_head = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
    feedback_head->append(spinner_);
    feedback_head->append(status_);
    feedback_.append(*feedback_head);

    progress_.set_show_text(true);
    progress_.set_pulse_step(0.12);
    progress_.set_visible(false);
    feedback_.append(progress_);

    auto* log_scroll = Gtk::make_managed<Gtk::ScrolledWindow>();
    log_.set_editable(false);
    log_.set_cursor_visible(false);
    log_.set_wrap_mode(Gtk::WrapMode::WORD_CHAR);
    log_scroll->set_child(log_);
    log_scroll->set_min_content_height(140);
    activity_.set_child(*log_scroll);
    feedback_.append(activity_);

    feedback_.set_margin(18);
    feedback_.add_css_class("feedback");
}

void AgemirWindow::show_main() {
    stack_.set_visible_child("main");
}

void AgemirWindow::show_run() {
    refresh_projects();
    stack_.set_visible_child("run");
}

void AgemirWindow::show_generate() {
    stack_.set_visible_child("generate");
}

void AgemirWindow::show_import() {
    stack_.set_visible_child("import");
}

void AgemirWindow::show_benchmark() {
    stack_.set_visible_child("benchmark");
}

void AgemirWindow::show_settings() {
    refresh_settings();
    stack_.set_visible_child("settings");
}

void AgemirWindow::refresh_projects() {
    while (auto* child = projects_.get_first_child()) {
        projects_.remove(*child);
    }

    const int count = runtime_ ? agemir_runtime_project_count(runtime_) : 0;
    if (count < 1) {
        projects_.append(*make_label(
            "No registered projects. Import or generate a project first.",
            "subtitle"));
        return;
    }

    for (int i = 0; i < count; ++i) {
        AgemirProject project{};
        if (!agemir_runtime_project_at(runtime_, i, &project)) {
            continue;
        }
        auto* row = Gtk::make_managed<Gtk::ListBoxRow>();
        row->set_name(project.path);
        row->set_child(*make_label(Glib::ustring(project.name) + "\n" + project.path));
        projects_.append(*row);
    }
}

void AgemirWindow::refresh_settings() {
    if (!runtime_) {
        return;
    }

    updating_settings_ = true;

    std::array<char, 128> value{};
    if (agemir_runtime_get_setting(runtime_, "username", value.data(), value.size())) {
        user_name_.set_text(value.data());
    }
    if (agemir_runtime_get_setting(runtime_, "language", value.data(), value.size())) {
        language_.set_selected(std::max(1, std::atoi(value.data())) - 1);
    }

    std::array<char, 128> resolved{};
    std::array<char, 128> saved{};
    int automatic = 0;
    if (agemir_runtime_current_model(
            runtime_, resolved.data(), resolved.size(), &automatic)) {
        current_model_.set_text(std::string("Current model: ") + resolved.data() +
                                (automatic ? " (automatic)" : ""));
    }

    agemir_runtime_get_setting(runtime_, "model", saved.data(), saved.size());
    const bool is_auto = std::string(saved.data()) == "auto";
    automatic_model_.set_active(is_auto);
    custom_model_.set_text(is_auto ? "" : saved.data());

    auto values = Gtk::StringList::create({});
    const int model_count = agemir_runtime_model_count(runtime_);
    for (int i = 0; i < model_count; ++i) {
        AgemirModel model{};
        if (agemir_runtime_model_at(runtime_, i, &model)) {
            values->append(model.tag);
        }
    }
    catalog_model_.set_model(values);

    std::array<char, 64> provider_buf{};
    if (agemir_runtime_get_setting(
            runtime_, "provider", provider_buf.data(), provider_buf.size())) {
        loaded_provider_ = provider_buf.data();
    } else {
        loaded_provider_ = "ollama";
    }
    provider_.set_selected(static_cast<guint>(provider_index_for_id(loaded_provider_)));

    std::array<char, 256> url_buf{};
    if (agemir_runtime_get_setting(
            runtime_, "api_base_url", url_buf.data(), url_buf.size())) {
        saved_api_base_url_ = url_buf.data();
    } else {
        saved_api_base_url_.clear();
    }

    std::array<char, 128> api_model_buf{};
    if (agemir_runtime_get_setting(
            runtime_, "api_model", api_model_buf.data(), api_model_buf.size())) {
        saved_api_model_ = api_model_buf.data();
    } else {
        saved_api_model_.clear();
    }

    std::array<char, 16> key_set_buf{};
    saved_api_key_set_ =
        agemir_runtime_get_setting(
            runtime_, "api_key_set", key_set_buf.data(), key_set_buf.size()) &&
        std::string(key_set_buf.data()) == "1";

    // Never prefill PasswordEntry with secret text.
    api_key_.set_text("");
    displayed_provider_ = loaded_provider_;

    updating_settings_ = false;
    update_provider_controls();
}

std::string AgemirWindow::selected_provider_id() const {
    const guint index = provider_.get_selected();
    if (index < kProviders.size()) {
        return kProviders[index].id;
    }
    return "ollama";
}

void AgemirWindow::update_provider_controls() {
    const guint index = provider_.get_selected();
    const ProviderOption& opt =
        index < kProviders.size() ? kProviders[index] : kProviders[0];
    const bool is_ollama = std::string(opt.id) == "ollama";
    const bool matches_loaded = loaded_provider_ == opt.id;
    const bool provider_changed = displayed_provider_ != opt.id;
    displayed_provider_ = opt.id;

    // Clear any typed key whenever switching providers (including to Ollama)
    // so a secret entered for one provider can never be saved under another.
    if (provider_changed) {
        api_key_.set_text("");
    }

    ollama_section_.set_visible(is_ollama);
    online_provider_section_.set_visible(!is_ollama);

    if (is_ollama) {
        return;
    }

    api_base_url_.set_placeholder_text(opt.base_url_placeholder);
    api_model_.set_placeholder_text(opt.default_model);

    api_key_status_.remove_css_class("key-status-set");
    api_key_status_.remove_css_class("key-status-missing");
    api_key_status_.remove_css_class("muted");

    if (matches_loaded) {
        api_base_url_.set_text(saved_api_base_url_);
        api_model_.set_text(saved_api_model_);
        if (saved_api_key_set_) {
            api_key_status_.set_text("Key configured");
            api_key_status_.add_css_class("key-status-set");
            api_key_hint_.set_visible(true);
        } else {
            api_key_status_.set_text("No key set");
            api_key_status_.add_css_class("key-status-missing");
            api_key_hint_.set_visible(false);
        }
        test_connection_.set_sensitive(!busy_);
    } else {
        api_base_url_.set_text("");
        api_model_.set_text("");
        api_key_status_.set_text("Save settings to check or test this provider.");
        api_key_status_.add_css_class("muted");
        api_key_hint_.set_visible(false);
        test_connection_.set_sensitive(false);
    }
}

void AgemirWindow::save_settings() {
    if (!runtime_ || busy_) {
        return;
    }

    const std::string target_provider = selected_provider_id();
    const bool is_ollama = target_provider == "ollama";
    const auto lang = std::to_string(language_.get_selected() + 1);
    const auto user = user_name_.get_text();

    if (user.empty() || has_line_break(user)) {
        alert("Settings were not saved",
              "Name must be non-empty and contain no line breaks.",
              true);
        return;
    }

    std::string model = "auto";
    if (is_ollama) {
        const auto custom = custom_model_.get_text();
        if (!custom.empty()) {
            model = custom;
        } else if (!automatic_model_.get_active()) {
            auto values =
                std::dynamic_pointer_cast<Gtk::StringList>(catalog_model_.get_model());
            if (values && catalog_model_.get_selected() != GTK_INVALID_LIST_POSITION) {
                model = values->get_string(catalog_model_.get_selected());
            }
        }
        if (model.empty() || has_line_break(model)) {
            alert("Settings were not saved",
                  "Model tag must be non-empty and contain no line breaks.",
                  true);
            return;
        }
    }

    const auto base_url = api_base_url_.get_text();
    const auto api_model = api_model_.get_text();
    const auto api_key = api_key_.get_text();

    if (!is_ollama &&
        (has_line_break(base_url) || has_line_break(api_model) ||
         has_line_break(api_key))) {
        alert("Settings were not saved",
              "Provider settings must not contain line breaks.",
              true);
        return;
    }

    const std::string previous_provider = loaded_provider_;
    bool ok = agemir_runtime_set_setting(runtime_, "username", user.c_str()) &&
              agemir_runtime_set_setting(runtime_, "language", lang.c_str()) &&
              agemir_runtime_set_setting(runtime_, "provider", target_provider.c_str());

    if (ok && is_ollama) {
        ok = agemir_runtime_set_setting(runtime_, "model", model.c_str());
    } else if (ok) {
        ok = agemir_runtime_set_setting(runtime_, "api_base_url", base_url.c_str()) &&
             agemir_runtime_set_setting(runtime_, "api_model", api_model.c_str());
        if (ok && !api_key.empty()) {
            // Only overwrite the stored key when the user enters a new value.
            ok = agemir_runtime_set_setting(runtime_, "api_key", api_key.c_str());
        }
    }

    if (!ok) {
        if (previous_provider != target_provider) {
            agemir_runtime_set_setting(runtime_, "provider", previous_provider.c_str());
        }
        alert("Settings were not saved",
              is_ollama
                  ? "Name and model tag must be non-empty and contain no line breaks."
                  : "Check the API base URL (http/https), model name, and key length.",
              true);
        return;
    }

    api_key_.set_text("");
    refresh_settings();
    set_status("Settings saved.");
}

void AgemirWindow::test_provider_connection() {
    if (!runtime_ || busy_) {
        return;
    }

    if (selected_provider_id() != loaded_provider_) {
        alert("Save settings first",
              "Save your selected provider settings before testing the connection.",
              true);
        return;
    }

    if (worker_.joinable()) {
        worker_.join();
    }

    active_run_ = false;
    testing_provider_ = true;
    active_project_path_.clear();
    last_activity_.clear();

    begin_action("Testing provider connection…", false);
    progress_.set_text("Testing connection…");

    worker_ = std::thread([this] {
        std::array<char, 512> error{};
        const bool ok =
            agemir_runtime_test_provider(runtime_, error.data(), error.size()) != 0;
        {
            std::lock_guard<std::mutex> lock(result_mutex_);
            result_ok_ = ok;
            result_message_ = error[0] ? error.data()
                                       : (ok ? "Provider connection succeeded."
                                             : "Provider connectivity check failed.");
        }
        completed_.emit();
    });

    status_poll_ =
        Glib::signal_timeout().connect(sigc::mem_fun(*this, &AgemirWindow::refresh_status),
                                       250);
}

std::string AgemirWindow::format_phase_label(const std::string& phase) {
    if (phase.empty()) return "Working";
    if (phase == "preparing") return "Preparing";
    if (phase == "planning_spec") return "Planning specification";
    if (phase == "planning_architecture") return "Planning architecture";
    if (phase == "planning_tasks") return "Planning tasks";
    if (phase == "validating") return "Validating plan";
    if (phase == "repairing") return "Repairing plan";
    if (phase == "scaffolding") return "Scaffolding project";
    if (phase == "running") return "Running agent";
    if (phase == "retrying") return "Retrying task";
    if (phase == "completed") return "Completed";
    if (phase == "paused") return "Paused";
    if (phase == "failed") return "Failed";
    return phase;
}

void AgemirWindow::set_unsafe_controls(bool enabled) {
    for (auto* control : unsafe_controls_) {
        control->set_sensitive(enabled);
    }
}

void AgemirWindow::begin_action(const Glib::ustring& message, bool can_pause) {
    busy_ = true;
    pause_requested_ = false;
    set_unsafe_controls(false);
    pause_.set_sensitive(can_pause);
    spinner_.set_visible(true);
    spinner_.start();
    progress_.set_visible(true);
    progress_.set_fraction(0.0);
    progress_.set_text("Starting…");
    activity_.set_expanded(true);
    append_log(message);
    set_status(message);
}

void AgemirWindow::end_action() {
    spinner_.stop();
    spinner_.set_visible(false);
    pause_.set_sensitive(false);
    set_unsafe_controls(true);
}

void AgemirWindow::start(AgemirOperation op,
                         const std::string& path,
                         const std::string& name,
                         const std::string& description,
                         const std::string& model,
                         bool graphical) {
    if (!runtime_ || busy_) {
        return;
    }

    if ((op == AGEMIR_RUN_PROJECT && path.empty()) ||
        (op == AGEMIR_GENERATE_PROJECT &&
         (path.empty() || name.empty() || description.empty())) ||
        (op == AGEMIR_IMPORT_TEMPLATE && (path.empty() || description.empty()))) {
        alert("Invalid option", "Complete the required fields before continuing.", true);
        return;
    }

    if (worker_.joinable()) {
        worker_.join();
    }

    active_run_ = (op == AGEMIR_RUN_PROJECT);
    testing_provider_ = false;
    active_project_path_ = path;
    last_activity_.clear();

    const char* message =
        op == AGEMIR_RUN_PROJECT
            ? "Starting agent run…"
            : op == AGEMIR_GENERATE_TEMPLATE
                  ? "Starting template generation…"
                  : op == AGEMIR_RUN_BENCHMARK
                        ? "Starting hardware benchmark…"
                        : op == AGEMIR_IMPORT_TEMPLATE
                              ? "Starting project import…"
                              : "Starting project generation…";

    begin_action(message, false);

    worker_ = std::thread([this, op, path, name, description, model, graphical] {
        AgemirRequest request{};
        request.operation = op;
        request.project_path = path.empty() ? nullptr : path.c_str();
        request.project_name = name.empty() ? nullptr : name.c_str();
        request.description = description.empty() ? nullptr : description.c_str();
        request.model = model.empty() ? nullptr : model.c_str();
        request.graphical = graphical;

        std::array<char, 512> error{};
        const bool ok =
            agemir_runtime_execute(runtime_, &request, error.data(), error.size()) != 0;
        {
            std::lock_guard<std::mutex> lock(result_mutex_);
            result_ok_ = ok;
            result_message_ =
                error[0] ? error.data()
                         : (ok ? "Completed." : "The operation did not complete.");
        }
        completed_.emit();
    });

    status_poll_ =
        Glib::signal_timeout().connect(sigc::mem_fun(*this, &AgemirWindow::refresh_status),
                                       250);
}

void AgemirWindow::finish_request() {
    if (worker_.joinable()) {
        worker_.join();
    }
    status_poll_.disconnect();

    bool ok = false;
    std::string message;
    {
        std::lock_guard<std::mutex> lock(result_mutex_);
        ok = result_ok_;
        message = result_message_;
    }

    const bool was_provider_test = testing_provider_;
    busy_ = false;
    testing_provider_ = false;

    progress_.set_fraction(ok ? 1.0 : 0.0);
    progress_.set_text(ok ? "Complete" : "Stopped");
    append_log(message);
    set_status(message, !ok);
    end_action();

    if (was_provider_test) {
        update_provider_controls();
    }

    alert(ok ? "Agemir" : "Agemir error", message, !ok);
    if (!was_provider_test) {
        show_main();
    }
}

bool AgemirWindow::refresh_status() {
    if (!busy_ || !runtime_) {
        return busy_;
    }

    if (testing_provider_) {
        progress_.pulse();
        progress_.set_text("Testing connection…");
        return true;
    }

    AgemirStatus status{};
    if (!agemir_runtime_get_status(
            runtime_,
            active_project_path_.empty() ? nullptr : active_project_path_.c_str(),
            &status)) {
        progress_.pulse();
        return true;
    }

    if (status.total_tasks > 0) {
        const double fraction =
            static_cast<double>(status.completed_tasks) / status.total_tasks;
        progress_.set_fraction(fraction);
        progress_.set_text(std::to_string(status.completed_tasks) + " / " +
                           std::to_string(status.total_tasks));
    } else {
        progress_.pulse();
        progress_.set_text(format_phase_label(status.phase));
    }

    const std::string phase = status.phase[0] ? status.phase : "";
    std::string line = format_phase_label(phase);
    if (status.current_task[0]) {
        line += " · " + std::string(status.current_task);
    }
    if (status.retry_attempt > 0) {
        line += " · attempt " + std::to_string(status.retry_attempt);
    }
    if (status.reason[0]) {
        line += " · " + std::string(status.reason);
    }

    const bool failed = status.failed || phase == "failed";
    set_status(line, failed);

    std::string detail;
    if (status.current_file[0]) {
        detail = std::string("File: ") + status.current_file;
    } else if (status.current_command[0]) {
        detail = std::string("Command: ") + status.current_command;
    }

    const std::string activity = detail.empty() ? line : line + "\n" + detail;
    if (activity != last_activity_) {
        append_log(activity);
        last_activity_ = activity;
    }

    pause_.set_sensitive(active_run_ &&
                         (phase == "running" || phase == "retrying") &&
                         !status.pause_requested && !pause_requested_);
    return true;
}

void AgemirWindow::request_pause() {
    std::array<char, 256> error{};
    if (runtime_ &&
        agemir_runtime_pause(
            runtime_, active_project_path_.c_str(), error.data(), error.size())) {
        pause_requested_ = true;
        pause_.set_sensitive(false);
        set_status("Pause requested. Agemir stops at the next safe checkpoint.");
    } else {
        alert("Could not pause", error.data(), true);
    }
}

void AgemirWindow::choose_file(Gtk::Entry& target, bool folder) {
    chooser_target_ = &target;
    chooser_ = Gtk::FileChooserNative::create(
        folder ? "Choose project folder" : "Choose filled template",
        *this,
        folder ? Gtk::FileChooser::Action::SELECT_FOLDER
               : Gtk::FileChooser::Action::OPEN,
        "Select",
        "Cancel");
    chooser_->signal_response().connect(
        sigc::mem_fun(*this, &AgemirWindow::complete_choose));
    chooser_->show();
}

void AgemirWindow::complete_choose(int response) {
    if (response == Gtk::ResponseType::ACCEPT && chooser_target_) {
        auto file = chooser_->get_file();
        if (file) {
            chooser_target_->set_text(file->get_path());
        }
    }
    chooser_target_ = nullptr;
    chooser_.reset();
}

void AgemirWindow::set_status(const Glib::ustring& value, bool error) {
    status_.set_text(value);
    status_.remove_css_class("status-ok");
    status_.remove_css_class("status-error");
    status_.add_css_class(error ? "status-error" : "status-ok");
}

void AgemirWindow::append_log(const Glib::ustring& value) {
    log_.get_buffer()->insert(log_.get_buffer()->end(), value + "\n");
}

void AgemirWindow::alert(const Glib::ustring& title,
                         const Glib::ustring& detail,
                         bool error) {
    auto dialog = Gtk::AlertDialog::create(title);
    dialog->set_detail(detail);
    if (error) {
        dialog->set_default_button(0);
    }
    dialog->show(*this);
}

void AgemirWindow::confirm_close() {
    if (busy_) {
        alert("Agemir is still running",
              "Pause or let the current operation finish before closing.",
              true);
        return;
    }

    auto dialog = Gtk::AlertDialog::create("Exit Agemir?");
    dialog->set_detail("The command-line equivalent returns to the shell.");
    dialog->set_buttons({"Cancel", "Exit"});
    dialog->set_cancel_button(0);
    dialog->set_default_button(1);
    dialog->choose(*this, [this, dialog](Glib::RefPtr<Gio::AsyncResult>& result) {
        if (dialog->choose_finish(result) == 1) {
            set_visible(false);
        }
    });
}
