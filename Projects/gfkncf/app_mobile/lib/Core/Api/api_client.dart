import 'dart:async';
import 'dart:convert';
import 'dart:io';

class ApiClient {
  ApiClient({required this.baseUrl, Duration? timeout})
    : _timeout = timeout ?? const Duration(seconds: 8);

  final String baseUrl;
  final Duration _timeout;

  Future<dynamic> getJson(String path) async {
    final httpClient = HttpClient();
    try {
      final request = await httpClient
          .getUrl(Uri.parse('$baseUrl/$path'))
          .timeout(_timeout);
      request.headers.contentType = ContentType.json;
      final response = await request.close().timeout(_timeout);
      final raw = await utf8.decoder.bind(response).join();

      if (response.statusCode < 200 || response.statusCode >= 300) {
        throw HttpException(
          'Unexpected status ${response.statusCode} for $path',
          uri: Uri.parse('$baseUrl/$path'),
        );
      }

      return jsonDecode(raw);
    } on TimeoutException {
      throw HttpException('Request timeout for $path');
    } finally {
      httpClient.close(force: true);
    }
  }
}
