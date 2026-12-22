#include <algorithm>
#include <chrono>
#include <format>
#include <iostream>
#include <vector>
#include <hidapi.h>
#include <iomanip>
#include <sstream>
#include <filesystem>
#include <fstream>
#include <string>
#include <cstdint>

#include <argh.h>

namespace {

    // ASTM E1381-95 / ANSI X3.4-1986 Control Characters
#define SOH 0x01 // Start of Heading
#define STX 0x02 // Start of Text
#define ETX 0x03 // End of Text
#define EOT 0x04 // End of Transmission
#define ENQ 0x05 // Enquiry
#define ACK 0x06 // Acknowledge
#define DLE 0x10 // Data Link Escape
#define NAK 0x15 // Negative Acknowledge
#define SYN 0x16 // Synchronous Idle
#define ETB 0x17 // End of Transmission Block

    // Format Effectors
#define LF  0x0A // Line Feed
#define CR  0x0D // Carriage Return



    // Target Device Constants
    // TODO: make discoverable or configurable
    /**
     * Vendor and Product ID for Contour Next USB device to read from
     */
    constexpr unsigned short target_vid = 0x1A79U;
    constexpr unsigned short target_pid = 0x7900U;


    bool debug_messages = false;
    std::string output_unit = "mmol";
    std::string provided_filename;

    void print_help(const std::string &app_name) {
        std::cout << "Usage: " << app_name << " [OPTION]...\n\
Read measurements from glucose meter device \n\
\n\
  -d, --debug                  display debug messages\n\
  -u, --unit=UNIT              choose output measurement unit. UNIT types are [mmol] (for mmol per liter; default unit) or [mg] (mg per dL)\n\
  -f, --filename=FILENAME                  set output filename. Overrides automatic filename creation.\n\
\n";
    }


    bool parse_options(const char **argv) {
        argh::parser cmdl({"-u", "--unit", "-d", "--debug", "-f", "--filename"});
        cmdl.parse(argv);

        const std::filesystem::path fullPath = cmdl[0];
        const auto app_name = fullPath.filename().string();

        debug_messages = cmdl[{"d", "debug"}];

        if (debug_messages) {
            std::cout << "Debug mode is on\n";
        }

        if (cmdl[{"h", "help"}]) {
            print_help(app_name);
            return false;
        }


        if (std::string provided_unit = cmdl({"u", "unit"}).str(); !provided_unit.empty()) {
            if (provided_unit == "mmol") {
                if (debug_messages) {
                    std::cout << "Provided unit = mmol/L (EU)\n";
                }
                output_unit = provided_unit;
            } else if (provided_unit == "mg") {
                if (debug_messages) {
                    std::cout << "Provided unit = mg/dL (US)\n";
                }
                output_unit = provided_unit;
            } else {
                std::cerr << "Invalid value for unit: " << provided_unit << '\n';
                return false;
            }
        }

        if (std::string filename_str = cmdl({"f", "filename"}).str(); !filename_str.empty()) {
            provided_filename = filename_str;
        }

        return true;
    }


    // Function to calculate the checksum
    char calculate_checksum(const char *frame, const int length) {
        unsigned int sum = 0;
        for (int i = 0; i < length; i++) {
            sum += static_cast<unsigned char>(frame[i]);
        }
        char checksum[3];
        if (debug_messages) {
            std::cout << std::format("Checksum: {:02X}", sum % 256) << std::endl;
        }
        return checksum[0] == '0' ? checksum[1] : checksum[0]; // Simplified for example
    }

    std::vector<std::string> split(const std::string &s, const char delimiter) {
        std::vector<std::string> tokens;
        std::string token;
        std::stringstream ss(s);
        while (std::getline(ss, token, delimiter)) {
            tokens.emplace_back(token);
        }
        return tokens;
    }

    std::string string_to_hex_stringstream(const std::string &input) {
        std::stringstream ss;
        ss << std::hex << std::setfill('0');
        for (const unsigned char c: input) {
            // Cast to an unsigned integer type (e.g., uint8_t or int) to avoid
            // potential sign issues with 'char' and to correctly use manipulators.
            ss << std::setw(2) << static_cast<int>(c);
        }
        return ss.str();
    }

    std::string bytes_to_hex(const std::vector<unsigned char> &bytes) {
        std::stringstream ss;

        // Set output stream to use hexadecimal notation
        ss << std::hex << std::uppercase;

        // Set the fill character to '0'
        ss.fill('0');

        for (const unsigned char b: bytes) {
            // Cast the unsigned char to an int before printing
            // to ensure it's treated as a number, not a character.
            // Set width to 2 characters for each byte (e.g., "0A", "FF")
            ss << std::setw(2) << static_cast<int>(b);
        }

        return ss.str();
    }


    bool has_enq(std::vector<unsigned char> buffer) {
        constexpr char target = ENQ;

        if (const auto it = std::ranges::find(buffer, target); it != buffer.end()) {
            if (debug_messages) {
                std::cout << "'" << target << "' found in the vector." << std::endl;
            }
            return true;
        }

        if (debug_messages) {
            std::cout << "'" << target << "' not found." << std::endl;
        }
        return false;
    }

    void remove_trailing_zeros(std::vector<unsigned char> &vec) {
        // Find the first element from the end that does not match the value
        size_t new_size = vec.size();
        while (new_size > 0 && vec[new_size - 1] == 0) {
            new_size--;
        }
        // Resize the vector to the new size
        vec.resize(new_size);
    }

    void remove_cr_lf(std::vector<unsigned char> &vec) {
        // Remove all occurrences of '\r'
        std::erase(vec, '\r');

        // Remove all occurrences of '\n'
        std::erase(vec, '\n');
    }

    bool vector_contains_substring(std::vector<unsigned char> &vec, const std::string &sub) {
        // std::search finds the first occurrence of the sequence defined by
        // [searchTerm.begin(), searchTerm.end()) within [data.begin(), data.end()).
        const auto it = std::ranges::search(vec, sub).begin();

        // If std::search reaches the end of the data vector without finding the sequence,
        // it returns data.end(). Otherwise, it returns an iterator to the start of the found sequence.
        return it != vec.end();
    }

    void parse_frame(const std::vector<unsigned char> &buffer) {
        // Strip first 4 bytes
        std::string str(buffer.begin() + 4, buffer.end());

        // Remove special bytes (< 0x21h) from head
        const auto it = std::find_if(str.begin(), str.begin() + 2, [](const unsigned char c) {
            return c >= 0x21;
        });
        str.erase(str.begin(), it);

        // Remove everything from tail if special bytes found (< 0x21h)
        const auto first = std::ranges::find_if(str, [](const unsigned char c) {
            return c < 21;
        });

        if (first != str.end()) {
            str.erase(first, str.end());
        }

        if (debug_messages) {
            std::cout << "Frame: " << str << std::endl; // Output: c++
        }

        //    const unsigned char record_type_id = buffer[4];
        //    if (record_type_id != 'H') {
        //        std::cerr << "Invalid record type." << std::endl;
        //      return;
        //    }

        // unsigned char fieldDelimiter = buffer[5];
        // unsigned char repeatDelimiter = buffer[6];
        // unsigned char componentDelimiter = buffer[7];
        // unsigned char escapeCharacter = buffer[8];
        //
        // std::cout << "Field delimiter: " << fieldDelimiter << std::endl;
        // std::cout << "Repeat delimiter: " << repeatDelimiter << std::endl;
        // std::cout << "Component delimiter: " << componentDelimiter << std::endl;
        // std::cout << "Escape character: " << escapeCharacter << std::endl;;
    }



    bool write_frame(hid_device *device_handle, const std::vector<unsigned char> &frame) {
        const int result = hid_write(device_handle, const_cast<unsigned char *>(frame.data()), static_cast<int>(frame.size()));
        if (result < 0) {
            std::wcerr << "Failed to write to device: " << hid_error(device_handle) << ", result : " << result << std::endl;
            return false;
        }
        return true;
    }


    void print_buffer(const std::vector<unsigned char> &read_buffer) {
        std::cout << "Bytes: ";

        for (const unsigned char next_char: read_buffer) {
            std::cout << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(next_char) << " ";
        }

        std::cout << std::dec << std::endl;
    }


    bool read_input_report(hid_device *device_handle, std::vector<std::string> &records_read,
                           unsigned int input_report_length) {

        std::vector<unsigned char> read_buffer(input_report_length);
        std::vector<unsigned char> frame_buffer;

        while (true) {

            std::fill(read_buffer.begin(), read_buffer.end(), 0);

            int transferred = 0;

            const int result = hid_read_timeout(device_handle, read_buffer.data(), static_cast<int>(input_report_length), 2000);
            std::cout << "Read " << result << " bytes" << std::endl;

            if (result == 0)
                break;

            if (result < 0) {
                std::wcerr << "Reading failed: " << hid_error(device_handle) << ", result: " << result << std::endl;
                return false;
            }

            remove_trailing_zeros(read_buffer);
            print_buffer(read_buffer);
            parse_frame(read_buffer);

            if (read_buffer[4] == 0x04 && read_buffer[5] == 0x02 && read_buffer[6] == 0x31 && read_buffer[7] == 0x48) {
                // Found initial header record
                std::cout << "Found initial header record" << std::endl;
                // Expecting more frames
                frame_buffer.insert(frame_buffer.end(), read_buffer.begin() + 6, read_buffer.end());
            } else if (read_buffer[4] != 0x02) {
                // Found next frame
                std::cout << "Found next frame" << std::endl;
                // Add to frame_buffer
                // check for end of record and strip it if found
                std::string terminator{0x0d, 0x0a, 0x05};
                if (vector_contains_substring(read_buffer, terminator)) {
                    std::cout << "Found terminator" << std::endl;
                    auto it = std::ranges::find(read_buffer, 0x0d);
                    frame_buffer.insert(frame_buffer.end(), read_buffer.begin() + 4, it);
                    // append to records and return
                    records_read.emplace_back(frame_buffer.begin(), frame_buffer.end());
                    frame_buffer.clear();
                    break;
                }
                std::string newline{0x0d, 0x0a};
                if (vector_contains_substring(read_buffer, newline)) {
                    std::cout << "Found newline" << std::endl;
                    auto it = std::ranges::find(read_buffer, 0x0d);
                    frame_buffer.insert(frame_buffer.end(), read_buffer.begin() + 4, it);
                    // append to records and continue
                    records_read.emplace_back(frame_buffer.begin(), frame_buffer.end());
                    frame_buffer.clear();
                    continue;
                }
                frame_buffer.insert(frame_buffer.end(), read_buffer.begin() + 4, read_buffer.end());
            } else if (read_buffer[4] == 0x02) {
                if (read_buffer[6] == 0x48) {
                    // new header record (second time)
                    std::cout << "new header record (second time)\nExpecting more frames" << std::endl;
                    // Expecting more frames
                    frame_buffer.insert(frame_buffer.end(), read_buffer.begin() + 5, read_buffer.end());
                    continue;
                }
                if (read_buffer[6] == 0x50) {
                    // found patient record
                    std::cout << "found patient record" << std::endl;
                    std::string newline{0x0d, 0x0a};
                    if (vector_contains_substring(read_buffer, newline)) {
                        auto it = std::ranges::find(read_buffer, 0x0d);
                        frame_buffer.insert(frame_buffer.end(), read_buffer.begin() + 5, it);
                        // append to records and return
                        records_read.emplace_back(frame_buffer.begin(), frame_buffer.end());
                        frame_buffer.clear();
                        break;
                    }
                    std::cerr << "Invalid data" << std::endl;
                }
                if (read_buffer[6] == 0x52) {
                    // found measurement record
                    std::cout << "found measurement record" << std::endl;
                    std::string cr_lf{0x0d, 0x0a};
                    std::string end_chars{0x0d, 0x17};
                    if (vector_contains_substring(read_buffer, cr_lf)) {
                        // todo: optimise
                        std::vector<unsigned char>::iterator it;
                        if (vector_contains_substring(read_buffer, end_chars)) {
                            it = std::ranges::search(read_buffer, end_chars).begin();
                        } else {
                            it = std::ranges::search(read_buffer, cr_lf).begin();
                        }
                        frame_buffer.insert(frame_buffer.end(), read_buffer.begin() + 5, it);
                        // add to record and return
                        records_read.emplace_back(frame_buffer.begin(), frame_buffer.end());
                        frame_buffer.clear();
                        break;
                    }
                    std::cerr << "Invalid data" << std::endl;
                }
                if (read_buffer[6] == 0x4C) {
                    // found termination record
                    std::string end_chars{0x0d, 0x03};
                    if (vector_contains_substring(read_buffer, end_chars)) {
                        auto it = std::ranges::search(read_buffer, end_chars).begin();
                        frame_buffer.insert(frame_buffer.end(), read_buffer.begin() + 5, it);
                        // add to record and return
                        records_read.emplace_back(frame_buffer.begin(), frame_buffer.end());
                        frame_buffer.clear();
                        break;
                    }
                    std::cerr << "Invalid data" << std::endl;
                }
            }

            std::cout << "Received so far: " << bytes_to_hex(frame_buffer) << std::endl;

        }

        return true;
    }


    bool send_command(hid_device *device_handle, const unsigned char command_char, const unsigned int length) {
        //std::cout << "Sending " << command_char << " command" << std::endl;

        std::vector<unsigned char> command_buffer(length, 0);
        command_buffer[4] = 0x01;
        command_buffer[5] = command_char;

        return write_frame(device_handle, command_buffer);
    }



    std::string create_file_name() {
        const auto now = std::chrono::system_clock::now();
        const auto today = std::chrono::floor<std::chrono::days>(now);
        const std::chrono::year_month_day ymd{today};
        const auto year = static_cast<int>(ymd.year());
        const auto month = static_cast<unsigned>(ymd.month());
        const auto day = static_cast<unsigned>(ymd.day());

        std::ostringstream oss;
        oss << "glucose_data_" << year << "-" << month << "-" << day << ".csv";

        return oss.str();
    }

    bool delete_file(const std::string &file_name) {
        try {
            // Attempt to remove the file
            if (std::filesystem::remove(file_name)) {
                if (debug_messages) {
                    std::cout << "File '" << file_name << "' deleted successfully." << std::endl;
                }
            } else {
                if (debug_messages) {
                    std::cout << "File '" << file_name << "' not found or could not be deleted." << std::endl;
                }
            }
        } catch (const std::filesystem::filesystem_error &ex) {
            // Catch potential exceptions, such as permission issues
            std::cerr << "Filesystem error: " << ex.what() << std::endl;
            return false;
        }
        return true;
    }

    int reset_contour_astm_session(hid_device *dev) {
        unsigned char report[65] = {0};

        report[0] = 0x00; // HID Report ID
        report[1] = 0x00; // Header padding
        report[2] = 0x00; // Header padding
        report[3] = 0x00; // Header padding
        report[4] = 0x01; // Length of ASTM payload (1 byte)
        report[5] = 0x04; // ASTM EOT (End of Transmission)

        // Send EOT to abort the queued transfer
        int res = hid_write(dev, report, sizeof(report));

        // Give the meter ~50-100ms to process the state reset, then drain any trailing report
        unsigned char discard_buf[65];
        while (hid_read_timeout(dev, discard_buf, sizeof(discard_buf), 50) > 0) {
            // Discard any final EOT/status response
            std::vector<unsigned char> vec(std::begin(discard_buf), std::end(discard_buf));
            print_buffer(vec);
            std::cout << "Discarded EOT/status response from device." << std::endl;
        }

        return res;
    }

    void flush_hid_input_buffer(hid_device *dev, int OutputReportByteLength) {

        unsigned char dummy_buf[65]; // Size to your max report length + 1

        while (true) {
            send_command(dev, ACK, OutputReportByteLength);
            int res = hid_read_timeout(dev, dummy_buf, sizeof(dummy_buf), 100);

            // 3. Stop when the device stops replying (queue is empty)
            if (res <= 0) {
                break;
            }


            std::cout << "Discarded " << res << " bytes from HID input buffer." << std::endl;
        }

    }


    void print_report_descriptor(hid_device *dev) {
        if (!dev) {
            fprintf(stderr, "Invalid device handle.\n");
            return;
        }

        unsigned char desc[HID_API_MAX_REPORT_DESCRIPTOR_SIZE];
        int res = hid_get_report_descriptor(dev, desc, sizeof(desc));

        if (res < 0) {
            fprintf(stderr, "Failed to get report descriptor: %ls\n", hid_error(dev));
            return;
        }

        printf("Report Descriptor (%d bytes):\n", res);
        for (int i = 0; i < res; i++) {
            printf("0x%02X ", desc[i]);
            if ((i + 1) % 16 == 0) {
                printf("\n");
            }
        }
        if (res % 16 != 0) {
            printf("\n");
        }
    }

}

int main(int argc, const char *argv[]) {

    if (!parse_options(argv)) {
        return EXIT_FAILURE;
    }

    int MAX_STR = 255;
    unsigned char buf[65];
    wchar_t wstr[255];

    auto res = hid_init();
    if (res != 0) {
        std::wcerr << "Failed to initialize HIDAPI: " << hid_error(NULL) << '\n';
        return EXIT_FAILURE;
    }


    hid_device *handle = hid_open(target_vid, target_pid, NULL);
    if (handle == nullptr) {
        std::wcerr << "Failed to connect to device: " << hid_error(NULL)  << '\n';
        res = hid_exit();
        if (res != 0) {
            std::wcerr << "Failed to finalize HIDAPI: " << hid_error(NULL) << '\n';
        }
        return EXIT_FAILURE;
    }


    std::cout << "Successfully connected to Contour Next device." << std::endl;

    // Read the Manufacturer String
    res = hid_get_manufacturer_string(handle, wstr, MAX_STR);
    printf("Manufacturer String: %ls\n", wstr);

    // Read the Product String
    res = hid_get_product_string(handle, wstr, MAX_STR);
    printf("Product String: %ls\n", wstr);

    // Read the Serial Number String
    res = hid_get_serial_number_string(handle, wstr, MAX_STR);
    printf("Serial Number String: (%d) %ls\n", wstr[0], wstr);

    // Read Indexed Strings

    int i = 1;

    // Loop until the device rejects the index or a reasonable cap is reached
    while (i < 256) {
        int res = hid_get_indexed_string(handle, i, wstr, 256);
        if (res < 0) {
            // Note: Some devices leave gaps in string indices,
            // so you may want to check a few indices past the first failure.
            break;
        }
        printf("Indexed String %d: %ls\n", i, wstr);
        i++;
    }

    print_report_descriptor(handle);

    auto OutputReportByteLength = 65;
    auto InputReportByteLength = 65;



    //std::cout << "Sent reset command to device. Result: " << reset_contour_astm_session(handle) << std::endl;


    //flush_hid_input_buffer(handle, OutputReportByteLength);

    // Send X
    std::cout << "Sending X command..." << std::endl;
    if (!send_command(handle, 'X', OutputReportByteLength)) {
        return EXIT_FAILURE;
    }

    std::vector<std::string> header_record;

    int read = read_input_report(handle, header_record, InputReportByteLength);
    if (!read) {
        std::cerr << "Error reading frame." << std::endl;
        return EXIT_FAILURE;
    }
    std::string header = header_record[0];
    std::cout << "Read1: " << header << std::endl;
    std::cout << "Read2: " << string_to_hex_stringstream(header) << std::endl;
    std::cout << "Read3 " << header.size() << " bytes." << std::endl;


    // Send ACK
    std::cout << "Sending ACK command..." << std::endl;
    if (!send_command(handle, ACK, OutputReportByteLength)) {
        return EXIT_FAILURE;
    }


    // read response (header)

    read = read_input_report(handle, header_record, InputReportByteLength);
    if (!read) {
        std::cerr << "Error reading frame." << std::endl;
        return EXIT_FAILURE;
    }

    header = header_record[0];
    std::cout << "Read1: " << header << std::endl;
    std::cout << "Read2: " << string_to_hex_stringstream(header) << std::endl;
    std::cout << "Read3 " << header.size() << " bytes." << std::endl;


    if (header[1] != 'H') {
        std::cerr << "Couldn't find header" << std::endl;
        return EXIT_FAILURE;
    }

    if (debug_messages) {
        std::cout << "Found header record" << std::endl;
        std::cout << "Record: " << header << std::endl;
    }

    std::vector<std::string> header_tokens = split(header, '|');
    // for (const auto& token : header_tokens) {
    //     std::cout << "Found token: " << token << std::endl;
    // }
    unsigned int measurements_on_device = std::stoul(header_tokens[6]);


    if (measurements_on_device == 0) {
        std::cout << "No measurements found on device" << std::endl;
        return EXIT_FAILURE;
    } else {
        std::cout << "Found " << measurements_on_device << " measurements on device" << std::endl;
    }

    // Send ACK
    if (!send_command(handle, ACK, OutputReportByteLength)) {
        return EXIT_FAILURE;
    }


    // Read response
    std::vector<std::string> next_records;

    read = read_input_report(handle, next_records, InputReportByteLength);
    if (!read) {
        std::cerr << "Error reading frame." << std::endl;
        return EXIT_FAILURE;
    }

    std::string patient = next_records[0];

    if (patient[1] != 'P') {
        std::cerr << "Expected patient record" << std::endl;

        return EXIT_FAILURE;
    }

    if (debug_messages) {
        std::cout << "Patient record:" << std::endl;
        //std::cout << "Read: " << string_to_hex_stringstream(header) << std::endl;
        //std::cout << "Read " << header.size() << " bytes." << std::endl;
        std::cout << "Record: " << header << std::endl;
    }


    // Send ACK
    if (!send_command(handle, ACK, OutputReportByteLength)) {
        return EXIT_FAILURE;
    }

    std::cout << "Reading " << measurements_on_device << " measurements" << std::endl;

    std::string file_name = create_file_name();

    // Delete file

    if (!delete_file(file_name)) {
        return EXIT_FAILURE;
    };

    // Create and open file
    std::ofstream output_file(file_name);

    if (!output_file.is_open()) {
        std::cerr << "Error opening file: " << file_name << std::endl;
        return EXIT_FAILURE;
    }

    output_file << "date_time,mmol_l,meal_ctx" << std::endl;

    // Read measurements
    for (unsigned int i = 0; i < measurements_on_device; i++) {
        std::vector<std::string> measurement_record;

        read = read_input_report(handle, measurement_record, InputReportByteLength);
        if (!read) {
            std::cerr << "Error reading frame." << std::endl;
            return EXIT_FAILURE;
        }

        std::string measurement = measurement_record[0];
        //std::cout << "Measurement record - " << std::endl;
        //std::cout << "Read: " << string_to_hex_stringstream(measurement) << std::endl;
        //std::cout << "Read " << measurement.size() << " bytes." << std::endl;
        if (debug_messages) {
            std::cout << "Record: " << measurement << std::endl;
        }

        if (measurement[1] != 'R') {
            std::cerr << "Couldn't find measurement" << std::endl;
            return EXIT_FAILURE;
        }

        // todo: extract data

        std::vector<std::string> measurement_tokens = split(measurement, '|');

        // write to file
        // Format: yyyy-MM-dd HH:mm:ss
        std::stringstream timestamp;
        timestamp << measurement_tokens[8][0] << measurement_tokens[8][1] << measurement_tokens[8][2] <<
                measurement_tokens[8][3] << "-";
        timestamp << measurement_tokens[8][4] << measurement_tokens[8][5] << "-";
        timestamp << measurement_tokens[8][6] << measurement_tokens[8][7] << " ";
        timestamp << measurement_tokens[8][8] << measurement_tokens[8][9] << ":";
        timestamp << measurement_tokens[8][10] << measurement_tokens[8][11] << ":";
        timestamp << measurement_tokens[8][12] << measurement_tokens[8][13];

        std::stringstream meal_ctx;
        if (measurement_tokens[6][1] == '/') {
            std::string val;
            switch (measurement_tokens[6][0]) {
                case 'B': {
                    val = "Preprandial";
                    break;
                }
                case 'A': {
                    val = "Postprandial";
                    break;
                }
                case 'F': {
                    val = "Fasting";
                    break;
                }
                default: {
                    val = "Unknown";
                    break;
                }
            }
            meal_ctx << "," << val;
        }
        output_file << timestamp.str() << "," << measurement_tokens[3] << meal_ctx.str() << std::endl;

        // Send ACK
        if (!send_command(handle, ACK, OutputReportByteLength)) {
            return EXIT_FAILURE;
        }
    }

    // TODO: check that close succeeded?
    output_file.close();

    // TODO: delete file on errors or incomplete read?


    // Read response
    std::vector<std::string> last_record;

    read = read_input_report(handle, last_record, InputReportByteLength);
    if (!read) {
        std::cerr << "Error reading frame." << std::endl;
        return EXIT_FAILURE;
    }

    const std::string &termination = last_record[0];
    //std::cout << "Read: " << string_to_hex_stringstream(termination) << std::endl;
    //std::cout << "Read " << termination.size() << " bytes." << std::endl;

    if (termination[1] != 'L') {
        std::cerr << "Expected termination record" << std::endl;
        return EXIT_FAILURE;
    }

    if (debug_messages) {
        std::cout << "Termination record:" << std::endl;
        std::cout << "Record: " << termination << std::endl;
    }

    // Send ACK
    if (!send_command(handle, ACK, OutputReportByteLength)) {
        return EXIT_FAILURE;
    }


    // Send EOT command

    // Cleanup
    std::cout << "Connection closed." << std::endl;
    return 0;
}
