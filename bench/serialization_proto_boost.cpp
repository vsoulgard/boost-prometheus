//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include "serialization_boost_benchmark.hpp"

int main()
{
    const std::size_t iterations = 10000;
    const std::vector<std::size_t> metric_counts = {60, 120, 600, 1200};

    print_csv_header(iterations);
    run_benchmark<boost::prometheus::format::prometheus_proto>(iterations, metric_counts);

    return 0;
}
