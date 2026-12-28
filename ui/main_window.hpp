#pragma once

#include "../agemir_api.h"

#include <gtkmm.h>

#include <mutex>
#include <string>
#include <thread>
#include <vector>

class AgemirWindow final : public Gtk::ApplicationWindow {
public:
    AgemirWindow();
    ~AgemirWindow() override;

private:
    void build_main_page();
    void build_run_page();
    void build_generate_page();
    void build_import_page();
    void build_benchmark_page();
    void build_settings_page();
    void build_feedback_bar();

    void show_main();
    void show_run();
    void show_generate();
    void show_import();
    void show_benchmark();
    void show_settings();

    void refresh_projects();
    void refresh_settings();
    void update_provider_controls();
    void save_settings();
    void test_provider_connection();
    std::string selected_provider_id() const;
    static std::string format_phase_label(const std::string& phase);

    void start(AgemirOperation op,
               const std::string& path = {},
               const std::string& name = {},
               const std::string& description = {},
               const std::string& model = {},
               bool graphical = false);
    void finish_request();
    bool refresh_status();
    void request_pause();

    void begin_action(const Glib::ustring& message, bool can_pause);
    void end_action();
    void set_unsafe_controls(bool enabled);

    void choose_file(Gtk::Entry& target, bool folder);
    void complete_choose(int response);

    void set_status(const Glib::ustring& value, bool error = false);
    void append_log(const Glib::ustring& value);
    void alert(const Glib::ustring& title, const Glib::ustring& detail, bool error = false);
    void confirm_close();

    AgemirRuntime* runtime_ = nullptr;
    std::thread worker_;
    std::mutex result_mutex_;
    Glib::Dispatcher completed_;
    sigc::connection status_poll_;

    Glib::RefPtr<Gtk::FileChooserNative> chooser_;
    Gtk::Entry* chooser_target_ = nullptr;

    bool busy_ = false;
    bool active_run_ = false;
    bool testing_provider_ = false;
    bool pause_requested_ = false;
    bool result_ok_ = false;
    bool updating_settings_ = false;

    std::string active_project_path_;
    std::string result_message_;
    std::string last_activity_;
    std::string loaded_provider_ = "ollama";
    std::string displayed_provider_ = "ollama";
    std::string saved_api_base_url_;
    std::string saved_api_model_;
    bool saved_api_key_set_ = false;

    std::vector<Gtk::Widget*> unsafe_controls_;

    Gtk::Box root_{Gtk::Orientation::VERTICAL, 0};
    Gtk::Stack stack_;
    Gtk::Box feedback_{Gtk::Orientation::VERTICAL, 6};

    Gtk::Box main_page_{Gtk::Orientation::VERTICAL, 12};
    Gtk::Box run_page_{Gtk::Orientation::VERTICAL, 12};
    Gtk::Box generate_page_{Gtk::Orientation::VERTICAL, 12};
    Gtk::Box import_page_{Gtk::Orientation::VERTICAL, 12};
    Gtk::Box benchmark_page_{Gtk::Orientation::VERTICAL, 12};
    Gtk::ScrolledWindow settings_scroll_;
    Gtk::Box settings_page_{Gtk::Orientation::VERTICAL, 12};

    Gtk::ListBox projects_;

    Gtk::Entry generated_name_;
    Gtk::Entry generated_path_;
    Gtk::TextView generated_description_;
    Gtk::CheckButton generated_graphical_{"Create a graphical project"};

    Gtk::Entry import_template_;
    Gtk::Entry import_path_;

    Gtk::Entry user_name_;
    Gtk::DropDown language_;

    Gtk::Box provider_section_{Gtk::Orientation::VERTICAL, 8};
    Gtk::DropDown provider_;
    Gtk::Box ollama_section_{Gtk::Orientation::VERTICAL, 8};
    Gtk::Label current_model_;
    Gtk::CheckButton automatic_model_{"Automatic (recommended for this hardware)"};
    Gtk::DropDown catalog_model_;
    Gtk::Entry custom_model_;

    Gtk::Box online_provider_section_{Gtk::Orientation::VERTICAL, 8};
    Gtk::Entry api_base_url_;
    Gtk::Entry api_model_;
    Gtk::PasswordEntry api_key_;
    Gtk::Label api_key_status_;
    Gtk::Label api_key_hint_;
    Gtk::Button test_connection_{"Test connection"};

    Gtk::Label status_;
    Gtk::Spinner spinner_;
    Gtk::ProgressBar progress_;
    Gtk::TextView log_;
    Gtk::Expander activity_{"Activity and status"};
    Gtk::Button pause_{"Pause after the current safe checkpoint"};
};
