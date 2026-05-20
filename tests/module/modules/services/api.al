#!al
# API service module

BASE_URL = "https://api.example.com"

function get(endpoint) {
  return BASE_URL + endpoint
}

function post(endpoint, data) {
  return BASE_URL + endpoint + "?" + data
}