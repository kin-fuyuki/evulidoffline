
#include <wx-3.2/wx/wx.h>
#include <wx-3.2/wx/listctrl.h>
#include <wx-3.2/wx/filedlg.h>
#include <wx-3.2/wx/imaglist.h>

#include <libpq-fe.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <string>
#include <vector>
#include <fstream>

using json = nlohmann::json;
namespace fs = std::filesystem;

static const std::string IMAGE_ROOT =
    "/drives/f/evulidcharacters/archive/hashed-data/";

static constexpr int PAGE_SIZE = 20;

struct Character {
    std::string name;
    std::string tags;
    std::string description;
    std::string image_hash;
    std::string image_path;
    std::string definition;
};

class Browser : public wxFrame {
    PGconn *db = nullptr;

    wxTextCtrl *search;
    wxTextCtrl *tagSearch;
    wxListCtrl *list;
    wxImageList *images;

    wxButton *previous;
    wxButton *next;
    wxStaticText *pageLabel;

    std::vector<Character> characters;

    int page = 0;
    int totalResults = 0;

    wxString W(const std::string &s) {
        return wxString::FromUTF8(s);
    }

    std::string imagePath(const std::string &hash) {
        if (hash.size() < 4)
            return "";

        return IMAGE_ROOT +
            hash.substr(0, 1) + "/" +
            hash.substr(1, 1) + "/" +
            hash.substr(2, 1) + "/" +
            hash.substr(3);
    }

    void UpdatePageControls() {
        int totalPages = (totalResults + PAGE_SIZE - 1) / PAGE_SIZE;

        pageLabel->SetLabel(
            wxString::Format(
                "Page %d / %d  |  %d results",
                page + 1,
                std::max(1, totalPages),
                totalResults
            )
        );

        previous->Enable(page > 0);
        next->Enable(page + 1 < totalPages);
    }

    void Search(wxCommandEvent &) {
        page = 0;
        LoadCharacters(
            search->GetValue().ToStdString(),
            tagSearch->GetValue().ToStdString(),
            true
        );
    }

    void Previous(wxCommandEvent &) {
        if (page <= 0)
            return;

        page--;

        LoadCharacters(
            search->GetValue().ToStdString(),
            tagSearch->GetValue().ToStdString(),
            false
        );
    }

    void Next(wxCommandEvent &) {
        if ((page + 1) * PAGE_SIZE >= totalResults)
            return;

        page++;

        LoadCharacters(
            search->GetValue().ToStdString(),
            tagSearch->GetValue().ToStdString(),
            false
        );
    }

    void LoadCharacters(
        const std::string &query,
        const std::string &tags,
        bool updateCount
    ) {
        characters.clear();
        list->DeleteAllItems();
        images->RemoveAll();

        if (updateCount) {
            const char *params[] = {
                query.c_str(),
                tags.c_str()
            };

            PGresult *count = PQexecParams(
                db,
                "SELECT COUNT(*) "
                "FROM chub_character_def "
                "WHERE definition->'data'->>'name' ILIKE '%' || $1 || '%' "
                "AND NOT EXISTS ("
                    "SELECT 1 "
                    "FROM unnest(string_to_array($2, ',')) AS wanted(tag) "
                    "WHERE btrim(wanted.tag) <> '' "
                    "AND NOT EXISTS ("
                        "SELECT 1 "
                        "FROM jsonb_array_elements_text("
                            "COALESCE(definition->'data'->'tags', '[]'::jsonb)"
                        ") AS actual(tag) "
                        "WHERE lower(actual.tag) = lower(btrim(wanted.tag))"
                    ")"
                ")",
                2, nullptr, params, nullptr, nullptr, 0
            );

            if (PQresultStatus(count) != PGRES_TUPLES_OK) {
                wxMessageBox(
                    W(PQresultErrorMessage(count)),
                    "Database error",
                    wxOK | wxICON_ERROR
                );

                PQclear(count);
                return;
            }

            totalResults = std::stoi(PQgetvalue(count, 0, 0));
            PQclear(count);
        }

        std::string offset = std::to_string(page * PAGE_SIZE);

        const char *pageParams[] = {
            query.c_str(),
            tags.c_str(),
            offset.c_str()
        };

        PGresult *res = PQexecParams(
            db,
            "SELECT definition, image_hash "
            "FROM chub_character_def "
            "WHERE definition->'data'->>'name' ILIKE '%' || $1 || '%' "
            "AND NOT EXISTS ("
                "SELECT 1 "
                "FROM unnest(string_to_array($2, ',')) AS wanted(tag) "
                "WHERE btrim(wanted.tag) <> '' "
                "AND NOT EXISTS ("
                    "SELECT 1 "
                    "FROM jsonb_array_elements_text("
                        "COALESCE(definition->'data'->'tags', '[]'::jsonb)"
                    ") AS actual(tag) "
                    "WHERE lower(actual.tag) = lower(btrim(wanted.tag))"
                ")"
            ") "
            "LIMIT 20 OFFSET $3::int",
            3, nullptr, pageParams, nullptr, nullptr, 0
        );

        if (PQresultStatus(res) != PGRES_TUPLES_OK) {
            wxMessageBox(
                W(PQresultErrorMessage(res)),
                "Database error",
                wxOK | wxICON_ERROR
            );

            PQclear(res);
            return;
        }

        images->Create(64, 64);

        for (int i = 0; i < PQntuples(res); i++) {
            try {
                Character c;

                c.definition = PQgetvalue(res, i, 0);

                json definition = json::parse(c.definition);
                json data = definition["data"];

                c.name = data.value("name", "");
                c.description = data.value("description", "");
                c.image_hash = PQgetvalue(res, i, 1);
                c.image_path = imagePath(c.image_hash);

                if (data.contains("tags") && data["tags"].is_array()) {
                    for (const auto &tag : data["tags"]) {
                        if (!c.tags.empty())
                            c.tags += ", ";

                        if (tag.is_string())
                            c.tags += tag.get<std::string>();
                        else
                            c.tags += tag.dump();
                    }
                }

                characters.push_back(c);

                wxImage thumbnail;

                if (!c.image_path.empty() &&
                    fs::exists(c.image_path) &&
                    thumbnail.LoadFile(W(c.image_path), wxBITMAP_TYPE_ANY)) {

                    thumbnail.Rescale(
                        64, 64,
                        wxIMAGE_QUALITY_HIGH
                    );

                    images->Add(wxBitmap(thumbnail));
                } else {
                    wxImage empty(64, 64);
                    empty.SetRGB(wxRect(0, 0, 64, 64), 45, 45, 45);
                    images->Add(wxBitmap(empty));
                }

                int index = list->InsertItem(
                    i,
                    W(c.name),
                    i
                );

                list->SetItem(index, 1, W(c.tags));
                list->SetItem(
                    index,
                    2,
                    W(c.description.substr(0, 220))
                );

                list->SetItemData(index, i);

            } catch (const std::exception &e) {
                wxLogWarning("%s", e.what());
            }
        }

        PQclear(res);

        list->SetImageList(images, wxIMAGE_LIST_SMALL);

        UpdatePageControls();

        SetStatusText(
            wxString::Format(
                "%d total results",
                totalResults
            )
        );
    }

    void SaveCharacter(wxListEvent &event) {
        int index = event.GetIndex();

        if (index < 0 || index >= (int)characters.size())
            return;

        const Character &c = characters[index];

        wxMenu menu;
        menu.Append(1, "Save JSON...");
        menu.Append(2, "Save image...");

        int choice = GetPopupMenuSelectionFromUser(menu);

        if (choice == 1) {
            wxFileDialog dialog(
                this,
                "Save character JSON",
                "",
                W(c.name + ".json"),
                "JSON file (*.json)|*.json",
                wxFD_SAVE | wxFD_OVERWRITE_PROMPT
            );

            if (dialog.ShowModal() != wxID_OK)
                return;

            std::ofstream file(dialog.GetPath().ToStdString());

            if (!file) {
                wxMessageBox("Cannot save JSON.");
                return;
            }

            file << c.definition;

            if (!file.good())
                wxMessageBox("Cannot write JSON file.");

        } else if (choice == 2) {
            if (c.image_path.empty() || !fs::exists(c.image_path)) {
                wxMessageBox(
                    "Profile image not found.",
                    "Evulid",
                    wxOK | wxICON_WARNING
                );
                return;
            }

            wxFileDialog dialog(
                this,
                "Save character image",
                "",
                W(c.name + ".png"),
                "PNG image (*.png)|*.png",
                wxFD_SAVE | wxFD_OVERWRITE_PROMPT
            );

            if (dialog.ShowModal() != wxID_OK)
                return;

            wxImage image;

            if (!image.LoadFile(W(c.image_path), wxBITMAP_TYPE_ANY)) {
                wxMessageBox("Cannot load profile image.");
                return;
            }

            if (!image.SaveFile(dialog.GetPath(), wxBITMAP_TYPE_PNG))
                wxMessageBox("Cannot save profile image.");
        }
    }

public:
    Browser(const std::string &initialSearch)
        : wxFrame(
            nullptr,
            wxID_ANY,
            "Evulid Character Browser",
            wxDefaultPosition,
            wxSize(1100, 700)
        ) {

        wxPanel *panel = new wxPanel(this);

        wxBoxSizer *layout = new wxBoxSizer(wxVERTICAL);
        wxBoxSizer *searchLayout = new wxBoxSizer(wxHORIZONTAL);
        wxBoxSizer *pageLayout = new wxBoxSizer(wxHORIZONTAL);

        search = new wxTextCtrl(
            panel,
            wxID_ANY,
            W(initialSearch),
            wxDefaultPosition,
            wxDefaultSize,
            wxTE_PROCESS_ENTER
        );

        search->SetHint("Character name...");

        tagSearch = new wxTextCtrl(
            panel,
            wxID_ANY,
            "",
            wxDefaultPosition,
            wxDefaultSize,
            wxTE_PROCESS_ENTER
        );

        tagSearch->SetHint("Tags: tag1,tag2,tag 3,...");

        wxButton *button = new wxButton(
            panel,
            wxID_ANY,
            "Search"
        );

        searchLayout->Add(search, 1, wxEXPAND | wxALL, 5);
        searchLayout->Add(tagSearch, 1, wxEXPAND | wxALL, 5);
        searchLayout->Add(button, 0, wxALL, 5);

        list = new wxListCtrl(
            panel,
            wxID_ANY,
            wxDefaultPosition,
            wxDefaultSize,
            wxLC_REPORT | wxLC_SINGLE_SEL
        );

        list->InsertColumn(0, "Character", wxLIST_FORMAT_LEFT, 220);
        list->InsertColumn(1, "Tags", wxLIST_FORMAT_LEFT, 300);
        list->InsertColumn(2, "Description", wxLIST_FORMAT_LEFT, 520);

        images = new wxImageList(64, 64);

        previous = new wxButton(panel, wxID_ANY, "Previous");
        next = new wxButton(panel, wxID_ANY, "Next");

        pageLabel = new wxStaticText(
            panel,
            wxID_ANY,
            "Page 1 / 1"
        );

        pageLayout->Add(previous, 0, wxALL, 5);
        pageLayout->Add(pageLabel, 1, wxALIGN_CENTER_VERTICAL | wxALL, 5);
        pageLayout->Add(next, 0, wxALL, 5);

        layout->Add(searchLayout, 0, wxEXPAND);
        layout->Add(list, 1, wxEXPAND | wxALL, 5);
        layout->Add(pageLayout, 0, wxEXPAND);

        panel->SetSizer(layout);

        CreateStatusBar();

        button->Bind(wxEVT_BUTTON, &Browser::Search, this);
        search->Bind(wxEVT_TEXT_ENTER, &Browser::Search, this);
        tagSearch->Bind(wxEVT_TEXT_ENTER, &Browser::Search, this);

        previous->Bind(wxEVT_BUTTON, &Browser::Previous, this);
        next->Bind(wxEVT_BUTTON, &Browser::Next, this);

        list->Bind(
            wxEVT_LIST_ITEM_SELECTED,
            &Browser::SaveCharacter,
            this
        );

        LoadCharacters(initialSearch, "", true);
    }

    ~Browser() {
        if (db)
            PQfinish(db);

        delete images;
    }

    bool Connect() {
        std::ifstream file("cfg.json");

        if (!file)
            return false;

        json cfg;
        file >> cfg;

        auto &d = cfg["database"];

        std::string conninfo =
            "host=" + d["host"].get<std::string>() +
            " port=" + std::to_string(d["port"].get<int>()) +
            " dbname=" + d["name"].get<std::string>() +
            " user=" + d["user"].get<std::string>() +
            " password=" + d["password"].get<std::string>();

        db = PQconnectdb(conninfo.c_str());

        return PQstatus(db) == CONNECTION_OK;
    }
};

class Evulid : public wxApp {
public:
    bool OnInit() override {
        wxInitAllImageHandlers();

        std::string initialSearch;

        if (argc > 1)
            initialSearch = argv[1].ToStdString();

        Browser *browser = new Browser(initialSearch);

        if (!browser->Connect()) {
            wxMessageBox(
                "Cannot connect to PostgreSQL.",
                "Evulid",
                wxOK | wxICON_ERROR
            );

            browser->Destroy();
            return false;
        }

        browser->Show();
        return true;
    }
};

wxIMPLEMENT_APP(Evulid);
